// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.toolbar.extensions;

import static androidx.test.espresso.Espresso.onView;
import static androidx.test.espresso.action.ViewActions.click;
import static androidx.test.espresso.assertion.PositionAssertions.isLeftOf;
import static androidx.test.espresso.assertion.ViewAssertions.matches;
import static androidx.test.espresso.matcher.RootMatchers.isPlatformPopup;
import static androidx.test.espresso.matcher.ViewMatchers.hasDescendant;
import static androidx.test.espresso.matcher.ViewMatchers.hasFocus;
import static androidx.test.espresso.matcher.ViewMatchers.hasSibling;
import static androidx.test.espresso.matcher.ViewMatchers.isActivated;
import static androidx.test.espresso.matcher.ViewMatchers.isDisplayed;
import static androidx.test.espresso.matcher.ViewMatchers.isSelected;
import static androidx.test.espresso.matcher.ViewMatchers.withContentDescription;
import static androidx.test.espresso.matcher.ViewMatchers.withId;
import static androidx.test.espresso.matcher.ViewMatchers.withText;

import static org.hamcrest.CoreMatchers.allOf;
import static org.hamcrest.CoreMatchers.containsString;
import static org.hamcrest.CoreMatchers.instanceOf;
import static org.hamcrest.CoreMatchers.not;
import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;
import static org.mockito.ArgumentMatchers.any;
import static org.mockito.ArgumentMatchers.anyString;
import static org.mockito.ArgumentMatchers.eq;
import static org.mockito.Mockito.doAnswer;
import static org.mockito.Mockito.mock;
import static org.mockito.Mockito.never;
import static org.mockito.Mockito.verify;
import static org.mockito.Mockito.when;

import static org.chromium.base.test.transit.ViewFinder.waitForNoView;
import static org.chromium.base.test.transit.ViewFinder.waitForView;

import android.app.Instrumentation;
import android.content.res.ColorStateList;
import android.os.SystemClock;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewConfiguration;
import android.view.ViewGroup;
import android.widget.TextView;

import androidx.test.espresso.Espresso;
import androidx.test.espresso.Root;
import androidx.test.espresso.ViewInteraction;
import androidx.test.espresso.matcher.RootMatchers;
import androidx.test.filters.LargeTest;
import androidx.test.platform.app.InstrumentationRegistry;

import org.hamcrest.Matchers;
import org.junit.After;
import org.junit.Before;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;

import org.chromium.base.Callback;
import org.chromium.base.ThreadUtils;
import org.chromium.base.test.transit.RootSpec;
import org.chromium.base.test.transit.ViewElement;
import org.chromium.base.test.util.Batch;
import org.chromium.base.test.util.CommandLineFlags;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.DisableIf;
import org.chromium.base.test.util.Features.EnableFeatures;
import org.chromium.base.test.util.ImportantFormFactors;
import org.chromium.chrome.browser.feature_engagement.TrackerFactory;
import org.chromium.chrome.browser.flags.ChromeSwitches;
import org.chromium.chrome.browser.multiwindow.MultiWindowUtils;
import org.chromium.chrome.browser.preferences.Pref;
import org.chromium.chrome.browser.profiles.Profile;
import org.chromium.chrome.browser.tabbed_mode.TabbedAppMenuPropertiesDelegate;
import org.chromium.chrome.browser.tabmodel.TabModelUtils;
import org.chromium.chrome.browser.ui.desktop_windowing.AppHeaderUtils;
import org.chromium.chrome.browser.ui.extensions.ExtensionTestMessageListener;
import org.chromium.chrome.browser.ui.extensions.ExtensionTestUtils;
import org.chromium.chrome.test.ChromeJUnit4ClassRunner;
import org.chromium.chrome.test.transit.ChromeTransitTestRules;
import org.chromium.chrome.test.transit.FreshCtaTransitTestRule;
import org.chromium.chrome.test.transit.page.WebPageStation;
import org.chromium.components.browser_ui.widget.textbubble.TextBubble;
import org.chromium.components.embedder_support.util.UrlConstants;
import org.chromium.components.embedder_support.view.ContentView;
import org.chromium.components.feature_engagement.FeatureConstants;
import org.chromium.components.feature_engagement.Tracker;
import org.chromium.components.user_prefs.UserPrefs;
import org.chromium.content_public.browser.WebContents;
import org.chromium.content_public.browser.test.util.TestTouchUtils;
import org.chromium.net.test.EmbeddedTestServer;
import org.chromium.ui.base.DeviceFormFactor;
import org.chromium.ui.base.UiAndroidFeatures;
import org.chromium.ui.listmenu.ListMenuButton;
import org.chromium.ui.util.ValueUtils;

import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeoutException;

/** End-to-end test for the extension toolbar on Desktop Android. */
@RunWith(ChromeJUnit4ClassRunner.class)
@Batch(Batch.PER_CLASS)
@CommandLineFlags.Add(ChromeSwitches.TEST_TYPE)
// @ImportantFormFactors may look redundant, but is actually essential to make this test run on CQ
// because android-desktop CQ builders run chrome_public_test_apk_desktop that only covers tests
// specific to desktop.
@ImportantFormFactors(DeviceFormFactor.DESKTOP)
public class ExtensionsToolbarTest {
    @Rule public TemporaryFolder mTempDir = new TemporaryFolder();

    @Rule
    public FreshCtaTransitTestRule mActivityTestRule =
            ChromeTransitTestRules.freshChromeTabbedActivityRule();

    private EmbeddedTestServer mTestServer;
    private Profile mProfile;
    private WebPageStation mPage;
    private final List<String> mInstalledTestExtensions = new ArrayList<>();

    @Before
    public void setUp() {
        mTestServer = mActivityTestRule.getTestServer();

        mPage = mActivityTestRule.startOnBlankPage();
        mProfile = mActivityTestRule.getProfile(/* incognito= */ false);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/google.html"));

        // Set the menu button pinning pref to 'pinned'.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, true));

        // Wait until the extensions toolbar is loaded.
        waitForView(withId(R.id.extensions_menu_button));
    }

    @After
    public void tearDown() {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    TextBubble.dismissBubbles();
                    if (mActivityTestRule.getActivity() != null) {
                        mActivityTestRule.getActivity().onTopResumedActivityChanged(true);
                    }
                });
        for (String id : new ArrayList<>(mInstalledTestExtensions)) {
            uninstallTestExtension(id);
        }
    }

    @Test
    @LargeTest
    public void testExtensionsMenu() throws IOException {
        loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        // Verify that the test extension is in the menu.
        waitForView(withText("Test Extension"));
    }

    @Test
    @LargeTest
    public void testPinnedActions() throws IOException {
        String extension1Id = loadBasicExtension("extension1", "Test Extension 1", "Test Action 1");
        String extension2Id = loadBasicExtension("extension2", "Test Extension 2", "Test Action 2");

        // Pin both extensions to the toolbar.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extension1Id, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extension2Id, true);

        // Ensure visibility of the toolbar actions.
        waitForView(withContentDescription("Test Action 1"));
        waitForView(withContentDescription("Test Action 2"));

        // Disable the extension 2.
        ExtensionTestUtils.disableExtension(mProfile, extension2Id);

        // The extension 2 should disappear.
        waitForNoView(withContentDescription("Test Action 2"));
    }

    /**
     * Tests that clicking on a second extension action will close a first if its popup was open.
     *
     * <p>This test corresponds to ClickingOnASecondActionClosesTheFirst test in
     * chrome/browser/ui/views/extensions/extensions_toolbar_desktop_interactive_uitest.cc.
     */
    @Test
    @LargeTest
    public void testClickingOnASecondActionClosesTheFirst() throws IOException {
        String alphaId =
                loadPopupExtension(
                        "alpha", "Alpha Extension", "Alpha Action", "alpha popup opened");
        String betaId =
                loadPopupExtension("beta", "Beta Extension", "Beta Action", "beta popup opened");

        // Pin both extensions.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, alphaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, betaId, true);
        waitForView(withContentDescription("Alpha Action"));
        waitForView(withContentDescription("Beta Action"));

        // To start, neither extensions should have any render frames (which here equates to no open
        // popups).
        assertEquals(0, ExtensionTestUtils.getRenderFrameHostCount(mProfile, alphaId));
        assertEquals(0, ExtensionTestUtils.getRenderFrameHostCount(mProfile, betaId));

        // Click on Alpha and wait for it to open the popup.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("alpha popup opened")) {
            clickViewWithContentDescription("Alpha Action");
            assertTrue(listener.waitUntilSatisfied());
        }
        // Verify that Alpha (and only Alpha) has an active frame (i.e., popup).
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, alphaId) == 1,
                "Alpha popup did not open");
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, betaId) == 0,
                "Beta popup should not be open");

        // Click on Beta. This should result in Beta's popup opening and Alpha's closing.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("beta popup opened")) {
            clickViewWithContentDescription("Beta Action");
            assertTrue(listener.waitUntilSatisfied());
        }
        // Beta (and only Beta) should have an active popup.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, betaId) == 1,
                "Beta popup did not open");
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, alphaId) == 0,
                "Alpha popup should have closed");
    }

    @Test
    @LargeTest
    public void testExtensionsMenuButtonState() throws IOException {
        loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Check the default state of the button.
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(R.string.acc_name_extensions_button));

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        // Verify that the test extension is in the menu.
        waitForView(withText("Test Extension"));

        // Block all extensions.
        waitForView(withId(R.id.extensions_menu_site_settings_toggle)).click();

        // Close the menu so Espresso can find views in the activity window again.
        Espresso.pressBack();

        // Check the button state after blocking all extensions.
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(R.string.acc_name_extensions_button_all_extensions_blocked));
    }

    /**
     * Tests that uninstalling an extension while its popup is open works correctly and closes the
     * popup.
     *
     * <p>This test corresponds to UninstallExtensionWithActivelyShownWidget test in
     * chrome/browser/ui/views/extensions/extensions_toolbar_desktop_interactive_uitest.cc.
     */
    @Test
    @LargeTest
    public void testUninstallExtensionWithActivelyShownWidget() throws IOException {
        String id =
                loadPopupExtension("extension", "Test Extension", "Test Action", "popup opened");

        // Pin the extension.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, id, true);
        waitForView(withContentDescription("Test Action"));

        // Click on the extension and wait for it to open the popup.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            clickViewWithContentDescription("Test Action");
            assertTrue(listener.waitUntilSatisfied());
        }

        // Verify that the extension has an active frame (i.e., popup).
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, id) == 1,
                "Popup did not open");

        // Uninstall the extension.
        uninstallTestExtension(id);

        // The extension should disappear from the toolbar.
        waitForNoView(withContentDescription("Test Action"));

        // The popup should be gone.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, id) == 0,
                "Popup should have closed");
    }

    @Test
    @LargeTest
    public void testUninstallPoppedOutExtension() throws IOException {
        String extensionId = loadPopupExtension("extension", "Extension", "Action", "popup opened");

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Click on the extension item.
            waitForView(withText("Extension")).click();
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure the popup has opened.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");

        // Uninstall the extension.
        uninstallTestExtension(extensionId);

        // The extension should disappear from the toolbar.
        waitForNoView(withContentDescription("Test Action"));

        // The popup should be gone.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 0,
                "Popup should have closed");
    }

    @Test
    @LargeTest
    public void testPinnedExtensionContextMenuIcon() throws IOException {
        String extensionName = "Test Extension";
        String extensionId = loadBasicExtension("extension", extensionName, "Test Action");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, false);

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        // Find the context menu button for the pinned extension.
        ViewInteraction contextMenuButton =
                onView(
                        allOf(
                                withId(R.id.extensions_menu_item_context_menu),
                                hasSibling(hasDescendant(withText(extensionName)))));

        // Verify the button does not have the activate state, which reflects that the action is
        // unpinned.
        contextMenuButton
                .check(matches(isDisplayed()))
                .check(matches(not(isActivated())))
                .check(matches(not(isSelected())));

        // Pin the extension.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);

        // Verify the button now has activate state.
        contextMenuButton
                .check(matches(isDisplayed()))
                .check(matches(isActivated()))
                .check(matches(not(isSelected())));
    }

    private String loadBasicExtension(String dirName, String name, String actionTitle)
            throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        """
                        {
                          "name": "%s",
                          "manifest_version": 3,
                          "version": "0.1",
                          "action": { "default_title": "%s" }
                        }
                        """,
                        name, actionTitle));
        return installTestExtension(dir);
    }

    /** Creates and loads an extension with action that can be triggered with command. */
    private String loadCommandExtension(
            String dirName, String name, String actionTitle, String command, String message)
            throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        """
                        {
                          "name": "%s",
                          "manifest_version": 3,
                          "version": "0.1",
                          "permissions": ["test"],
                          "action": { "default_title": "%s", "default_popup": "popup.html" },
                          "commands": {
                            "_execute_action": {
                              "suggested_key": { "default": "%s" },
                              "description": "A test command"
                            }
                          }
                        }
                        """,
                        name, actionTitle, command));
        writeFile(new File(dir, "popup.html"), "<html><script src=\"popup.js\"></script></html>");
        writeFile(
                new File(dir, "popup.js"),
                String.format("chrome.test.sendMessage('%s');", message));
        return installTestExtension(dir);
    }

    /** Creates and loads an extension with a content script that matches the given host. */
    private String loadContentScriptExtension(
            String dirName, String name, String actionTitle, String host) throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        "{"
                                + "  \"name\": \"%s\","
                                + "  \"manifest_version\": 3,"
                                + "  \"version\": \"0.1\","
                                + "  \"permissions\": [\"test\"],"
                                + "  \"host_permissions\": [\"%s\"],"
                                + "  \"content_scripts\": [{"
                                + "    \"matches\": [\"%s\"],"
                                + "    \"js\": [\"content.js\"]"
                                + "  }],"
                                + "  \"action\": { \"default_title\": \"%s\" }"
                                + "}",
                        name, host, host, actionTitle));
        writeFile(new File(dir, "content.js"), "console.log('injected');");
        return installTestExtension(dir);
    }

    /** Creates and loads an extension that requests host permissions on a specific site. */
    private String loadHostPermissionsExtension(
            String dirName, String name, String actionTitle, String host) throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        """
                        {
                          "name": "%s",
                          "manifest_version": 3,
                          "version": "0.1",
                          "permissions": ["test"],
                          "host_permissions": ["%s"]
                        }
                        """,
                        name, host));
        return installTestExtension(dir);
    }

    private String loadPopupExtension(
            String dirName, String name, String actionTitle, String message) throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        """
                        {
                          "name": "%s",
                          "manifest_version": 3,
                          "version": "0.1",
                          "permissions": ["test"],
                          "action": { "default_title": "%s", "default_popup": "popup.html" }
                        }
                        """,
                        name, actionTitle));
        writeFile(new File(dir, "popup.html"), "<html><script src=\"popup.js\"></script></html>");
        writeFile(
                new File(dir, "popup.js"),
                String.format("chrome.test.sendMessage('%s');", message));
        return installTestExtension(dir);
    }

    private String loadNtpOverrideExtension(String dirName, String name) throws IOException {
        File dir = mTempDir.newFolder(dirName);
        writeFile(
                new File(dir, "manifest.json"),
                String.format(
                        """
                        {
                          "name": "%s",
                          "manifest_version": 3,
                          "version": "0.1",
                          "permissions": ["test"],
                          "chrome_url_overrides": {
                            "newtab": "newtab.html"
                          }
                        }
                        """,
                        name));
        writeFile(new File(dir, "newtab.html"), "<html><body>Custom NTP</body></html>");
        return installTestExtension(dir);
    }

    private String installTestExtension(File dir) {
        String id = ExtensionTestUtils.loadUnpackedExtension(mProfile, dir);
        mInstalledTestExtensions.add(id);
        return id;
    }

    private void uninstallTestExtension(String id) {
        ExtensionTestUtils.uninstallExtension(mProfile, id);
        mInstalledTestExtensions.remove(id);
    }

    private void writeFile(File file, String contents) throws IOException {
        try (FileOutputStream outputStream = new FileOutputStream(file)) {
            outputStream.write(contents.getBytes(StandardCharsets.UTF_8));
        }
    }

    /**
     * Finds a view with the given content description in the current activity's view hierarchy and
     * performs a click on it directly on the UI thread.
     *
     * <p>This method is used to bypass Espresso's restrictions, specifically the {@code
     * RootViewWithoutFocusException} which occurs when a focusable popup (like an extension popup)
     * is open. In such cases, Espresso refuses to interact with the underlying activity window,
     * necessitating this manual view traversal and click execution.
     */
    private void clickViewWithContentDescription(String contentDescription) {
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    View root =
                            mActivityTestRule
                                    .getActivity()
                                    .getWindow()
                                    .getDecorView()
                                    .findViewById(android.R.id.content);
                    View target = findViewWithContentDescription(root, contentDescription);
                    if (target == null) {
                        throw new RuntimeException(
                                "View with content description '"
                                        + contentDescription
                                        + "' not found");
                    }
                    target.performClick();
                });
    }

    private View findViewWithContentDescription(View view, String contentDescription) {
        ThreadUtils.assertOnUiThread();
        if (contentDescription.equals(view.getContentDescription())) {
            return view;
        }
        if (view instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                View child =
                        findViewWithContentDescription(group.getChildAt(i), contentDescription);
                if (child != null) {
                    return child;
                }
            }
        }
        return null;
    }

    /**
     * Simulate keypresses. Unlike {@link KeyUtils.dispatchKeyEventToView}, this sends the key event
     * to the focused window.
     *
     * @param code The key code to send.
     * @param metaState The meta state to use alongside.
     */
    private void sendKeyEvent(int code, int metaState) {
        long eventTime = SystemClock.uptimeMillis();
        KeyEvent downEvent =
                new KeyEvent(eventTime, eventTime, KeyEvent.ACTION_DOWN, code, 0, metaState);
        KeyEvent upEvent =
                new KeyEvent(eventTime, eventTime, KeyEvent.ACTION_UP, code, 0, metaState);
        InstrumentationRegistry.getInstrumentation().sendKeySync(downEvent);
        InstrumentationRegistry.getInstrumentation().sendKeySync(upEvent);
    }

    @Test
    @LargeTest
    public void testExtensionsMenuButtonStateOnTabChange() throws IOException {
        String url1 = mTestServer.getURL("/chrome/test/data/android/simple.html");
        loadHostPermissionsExtension(
                "extension1", "Test Extension", "Test Action", url1.toString());
        String url2 = "about:blank";

        mPage = mPage.loadWebPageProgrammatically(url1);

        // Check the default state of the button (should be allowed since extension requested access
        // on url1).
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(
                        R.string.acc_name_extensions_button_any_extension_has_access));

        // Open the extensions menu and block all extensions on site 1.
        waitForView(withId(R.id.extensions_menu_button)).click();
        waitForView(withId(R.id.extensions_menu_site_settings_toggle)).click();

        // Close the menu so Espresso can find views in the activity window again.
        Espresso.pressBack();

        // Check the button state after blocking all extensions.
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(R.string.acc_name_extensions_button_all_extensions_blocked));

        // Navigate to site 2 (where extensions are not blocked).
        mPage = mPage.loadWebPageProgrammatically(url2);

        // Check that button state returns to default for the new site since extension doesn't
        // request access on url2.
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(R.string.acc_name_extensions_button));

        // Navigate back to site 1 (where extensions are blocked).
        mPage = mPage.loadWebPageProgrammatically(url1);

        // Check the button state is blocked again.
        waitForView(
                withId(R.id.extensions_menu_button),
                withContentDescription(R.string.acc_name_extensions_button_all_extensions_blocked));
    }

    @Test
    @LargeTest
    public void testMenuButtonVisibilityOnPinningPrefChange() throws IOException {
        loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Update the prefs to pinned.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, true));

        // Ensure the menu button is visible.
        waitForView(withId(R.id.extensions_menu_button));

        // Update the prefs to unpinned.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, false));

        // Ensure the menu button is not visible anymore.
        waitForNoView(withId(R.id.extensions_menu_button));
    }

    @Test
    @LargeTest
    public void testMenuButtonToggle() throws IOException {
        loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Update the prefs to pinned.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, true));

        // Ensure the menu button is visible.
        waitForView(withId(R.id.extensions_menu_button));

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        // Unpin the menu icon using the toggle.
        waitForView(withId(R.id.extensions_menu_button_pinning_toggle)).click();

        // Verify that the menu button remains visible while the menu is open, even when unpinned.
        waitForView(mActivityTestRule.getActivity(), withId(R.id.extensions_menu_button));

        // Close the menu.
        waitForView(withId(R.id.extensions_menu_close_button)).click();

        // Verify that the extensions menu button is no longer visible on the toolbar.
        waitForNoView(withId(R.id.extensions_menu_button));

        // Open the extensions menu via the app menu.
        waitForView(withId(R.id.menu_button_wrapper)).click();
        if (TabbedAppMenuPropertiesDelegate.isSubmenusEnabled(mActivityTestRule.getActivity())) {
            waitForView(withId(R.id.extensions_parent_menu_id)).click();
        }
        waitForView(withId(R.id.extensions_menu_menu_id)).click();

        // Wait for the extensions menu to open and verify that the menu button is visible while the
        // menu is open, even when unpinned.
        waitForView(withId(R.id.extensions_menu_close_button));
        waitForView(mActivityTestRule.getActivity(), withId(R.id.extensions_menu_button));

        // Pin the menu icon using the toggle.
        waitForView(withId(R.id.extensions_menu_button_pinning_toggle)).click();

        // Close the menu.
        waitForView(withId(R.id.extensions_menu_close_button)).click();

        // Verify the icon is still visible after the menu is closed.
        waitForView(withId(R.id.extensions_menu_button));
    }

    @Test
    @LargeTest
    public void testRequestAccessButtonGrantsSiteAccess() throws IOException {
        String url = mTestServer.getURL("/chrome/test/data/android/simple.html");
        String extensionId =
                loadContentScriptExtension("extension1", "Test Extension", "Test Action", url);

        ExtensionTestUtils.setWithholdHostPermissions(mProfile, extensionId, true);

        // Verify extension has no site access before
        assertFalse(ExtensionTestUtils.hasGrantedHostPermission(mProfile, extensionId, url));

        // Navigate to the site where the extension requests access.
        mPage = mPage.loadWebPageProgrammatically(url);

        // Add an active request for the extension
        WebContents webContents =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.getActivity().getActivityTab().getWebContents());
        ExtensionTestUtils.addHostAccessRequest(mProfile, webContents, extensionId);

        // Verify the request access button is visible and shows the count.
        waitForView(withId(R.id.extensions_request_access_button))
                .check(matches(withText("Allow 1?")));

        // Click the request access button.
        waitForView(withId(R.id.extensions_request_access_button)).click();

        // Verify the button text changes to "Allowed" and it becomes disabled.
        CriteriaHelper.pollUiThread(
                () -> {
                    TextView btn =
                            mActivityTestRule
                                    .getActivity()
                                    .findViewById(R.id.extensions_request_access_button);
                    if (btn == null) return false;
                    String expectedText =
                            mActivityTestRule
                                    .getActivity()
                                    .getString(
                                            R.string
                                                    .extensions_request_access_button_dismissed_text);
                    return !btn.isEnabled() && expectedText.equals(btn.getText().toString());
                });

        // Verify site access is granted after
        assertTrue(ExtensionTestUtils.hasGrantedHostPermission(mProfile, extensionId, url));
    }

    @Test
    @LargeTest
    public void testPinAndUnpinExtensionVisibility() throws IOException {
        String extensionId = loadBasicExtension("extension1", "Test Extension", "Test Action");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, false);

        // Verify the extension is not visible on the toolbar initially.
        waitForNoView(withContentDescription("Test Action"));

        // Pin the extension programmatically.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);

        // Verify the action appears on the toolbar.
        waitForView(withContentDescription("Test Action"));

        // Unpin the extension programmatically.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, false);

        // Verify the action disappears from the toolbar.
        waitForNoView(withContentDescription("Test Action"));
    }

    @Test
    @LargeTest
    public void testPinStateRetainedAfterDisableAndEnable() throws IOException {
        String extensionId = loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Pin the extension programmatically.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);

        // Verify the action appears on the toolbar.
        waitForView(withContentDescription("Test Action"));

        // Disable the extension.
        ExtensionTestUtils.disableExtension(mProfile, extensionId);

        // Verify the action disappears from the toolbar.
        waitForNoView(withContentDescription("Test Action"));

        // Re-enable the extension.
        ExtensionTestUtils.enableExtension(mProfile, extensionId);

        // Verify the action automatically reappears on the toolbar without needing to be re-pinned.
        waitForView(withContentDescription("Test Action"));
    }

    /**
     * Util method to simulate drag on an action.
     *
     * @param iconView The View of the action.
     * @param offset How much the action should be dragged horizontally. Positive value indicates
     *     rightward drag.
     * @param longpress Whether the drag should start with a longpress.
     */
    private void performDrag(View iconView, int offset, boolean longpress) {
        int width = iconView.getWidth();
        int height = iconView.getHeight();

        // We need to drag a bit further than our intended final position for the items to swap.
        int dragOverrun = (offset == 0) ? 0 : (width / 3 * (offset < 0 ? -1 : 1));

        int fromX = width / 2;
        int fromY = height / 2;
        int toX = width / 2 + offset + dragOverrun;
        int toY = height / 2;

        Instrumentation instrumentation = InstrumentationRegistry.getInstrumentation();

        int[] fromLocation = TestTouchUtils.getAbsoluteLocationFromRelative(iconView, fromX, fromY);
        int[] toLocation = TestTouchUtils.getAbsoluteLocationFromRelative(iconView, toX, toY);

        long downTime = TestTouchUtils.dragStart(instrumentation, fromLocation[0], fromLocation[1]);

        if (longpress) {
            SystemClock.sleep((long) (ViewConfiguration.getLongPressTimeout() * 1.5));
        }

        TestTouchUtils.dragTo(
                instrumentation,
                fromLocation[0],
                toLocation[0],
                fromLocation[1],
                toLocation[1],
                /* stepCount= */ 5,
                downTime);

        TestTouchUtils.dragEnd(instrumentation, toLocation[0], toLocation[1], downTime);
    }

    @Test
    @LargeTest
    public void testDragReorderExtensions() throws IOException {
        String alphaId = loadBasicExtension("alpha", "Alpha Extension", "Alpha Action");
        String betaId = loadBasicExtension("beta", "Beta Extension", "Beta Action");
        String gammaId = loadBasicExtension("gamma", "Gamma Extension", "Gamma Action");

        // Pin all extensions.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, alphaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, betaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, gammaId, true);
        waitForView(withContentDescription("Alpha Action"));
        waitForView(withContentDescription("Beta Action"));
        waitForView(withContentDescription("Gamma Action"));

        View root =
                mActivityTestRule
                        .getActivity()
                        .getWindow()
                        .getDecorView()
                        .findViewById(android.R.id.content);

        View alphaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Alpha Action"));
        View betaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Beta Action"));
        View gammaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Gamma Action"));

        // The order should be [A] [B] [G].
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Gamma Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {alphaId, betaId, gammaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));

        // Drag [A] to the position of [B].
        performDrag(alphaIcon, (int) (betaIcon.getX() - alphaIcon.getX()), /* longpress= */ true);

        // The order now should be [B] [A] [G].
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Alpha Action")));
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Gamma Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {betaId, alphaId, gammaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));

        // Drag [G] to the position of [B].
        performDrag(gammaIcon, (int) (betaIcon.getX() - gammaIcon.getX()), /* longpress= */ true);

        // The order now should be [G] [B] [A].
        onView(withContentDescription("Gamma Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Alpha Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {gammaId, betaId, alphaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));
    }

    @Test
    @LargeTest
    public void testKeyReorderExtensions() throws IOException {
        String alphaId = loadBasicExtension("alpha", "Alpha Extension", "Alpha Action");
        String betaId = loadBasicExtension("beta", "Beta Extension", "Beta Action");
        String gammaId = loadBasicExtension("gamma", "Gamma Extension", "Gamma Action");

        // Pin all extensions.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, alphaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, betaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, gammaId, true);
        waitForView(withContentDescription("Alpha Action"));
        waitForView(withContentDescription("Beta Action"));
        waitForView(withContentDescription("Gamma Action"));

        View root =
                mActivityTestRule
                        .getActivity()
                        .getWindow()
                        .getDecorView()
                        .findViewById(android.R.id.content);
        ExtensionActionListRecyclerView actionListView =
                root.findViewById(R.id.extension_action_list);

        View alphaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Alpha Action"));

        // The order should be [A] [B] [G].
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Gamma Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {alphaId, betaId, gammaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));

        // Focus [A]. Explicitly set focusableInTouchMode to true because the test runner starts in
        // touch mode and setInTouchMode(false) is asynchronous and flaky.
        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    alphaIcon.setFocusableInTouchMode(true);
                    alphaIcon.requestFocus();
                });
        assertTrue(ThreadUtils.runOnUiThreadBlocking(alphaIcon::hasFocus));

        // Move [A] right using Ctrl+DPAD_RIGHT.
        sendKeyEvent(KeyEvent.KEYCODE_DPAD_RIGHT, KeyEvent.META_CTRL_ON);
        CriteriaHelper.pollUiThread(
                () -> !actionListView.isLayoutRequested() && !actionListView.isAnimating());

        // The order now should be [B] [A] [G].
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Alpha Action")));
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Gamma Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {betaId, alphaId, gammaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(alphaIcon::hasFocus));

        // Move [A] left using Ctrl+DPAD_LEFT.
        sendKeyEvent(KeyEvent.KEYCODE_DPAD_LEFT, KeyEvent.META_CTRL_ON);
        CriteriaHelper.pollUiThread(
                () -> !actionListView.isLayoutRequested() && !actionListView.isAnimating());

        // The order should return to [A] [B] [G].
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        onView(withContentDescription("Beta Action"))
                .check(isLeftOf(withContentDescription("Gamma Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {alphaId, betaId, gammaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));
        assertTrue(ThreadUtils.runOnUiThreadBlocking(alphaIcon::hasFocus));
    }

    @Test
    @LargeTest
    public void testInstantDragWithTouchDoesNotReorder() throws IOException {
        String alphaId = loadBasicExtension("alpha", "Alpha Extension", "Alpha Action");
        String betaId = loadBasicExtension("beta", "Beta Extension", "Beta Action");

        // Pin both extensions.
        ExtensionTestUtils.setExtensionActionVisible(mProfile, alphaId, true);
        ExtensionTestUtils.setExtensionActionVisible(mProfile, betaId, true);
        waitForView(withContentDescription("Alpha Action"));
        waitForView(withContentDescription("Beta Action"));

        View root =
                mActivityTestRule
                        .getActivity()
                        .getWindow()
                        .getDecorView()
                        .findViewById(android.R.id.content);

        View alphaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Alpha Action"));
        View betaIcon =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> findViewWithContentDescription(root, "Beta Action"));

        // The order should be [A] [B].
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {alphaId, betaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));

        // Try to drag [A] to the position of [B] but without longpress.
        performDrag(alphaIcon, (int) (betaIcon.getX() - alphaIcon.getX()), /* longpress= */ false);

        // Confirm that the order has not changed.
        onView(withContentDescription("Alpha Action"))
                .check(isLeftOf(withContentDescription("Beta Action")));
        assertArrayEquals(
                "The data order should match Views.",
                new String[] {alphaId, betaId},
                ExtensionTestUtils.getPinnedActionIds(mProfile));
    }

    @Test
    @LargeTest
    public void testManifestSpecifiedExtensionCommand() throws IOException {
        String extensionId =
                loadCommandExtension(
                        "extension", "Extension", "Action", "Ctrl+Shift+1", "popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);

        // Listen for the background script to echo the command back.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Send key events to trigger extension action.
            sendKeyEvent(KeyEvent.KEYCODE_1, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure that the popup has opened.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open.");
    }

    @Test
    @LargeTest
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testExtensionCommandClosesPopupIfOpen() throws IOException {
        String extensionId =
                loadCommandExtension(
                        "extension", "Extension", "Action", "Ctrl+Shift+1", "popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);
        waitForView(withContentDescription("Action"));

        // Listen for the background script to echo the command back.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Send key events to trigger extension action.
            sendKeyEvent(KeyEvent.KEYCODE_1, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure the popup is open and has window focus before sending the key event.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");
        waitForPopupWindowFocus();

        // Send the same keypresses again.
        sendKeyEvent(KeyEvent.KEYCODE_1, KeyEvent.META_CTRL_ON | KeyEvent.META_SHIFT_ON);

        // Confirm that the popup has closed.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 0,
                "Popup did not close.");
    }

    @Test
    @LargeTest
    @EnableFeatures(UiAndroidFeatures.ANDROID_UNIFIED_KEYBOARD_SHORTCUTS)
    public void testNonExtensionCommandIsSentToApplicationWindow() throws IOException {
        String extensionId = loadPopupExtension("extension", "Extension", "Action", "popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);
        waitForView(withContentDescription("Action"));

        // Listen for the background script to echo the command back.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Click on the icon to show the popup.
            clickViewWithContentDescription("Action");
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure the popup is open and has window focus before sending the key event.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");
        waitForPopupWindowFocus();

        // Send Ctrl+T.
        sendKeyEvent(KeyEvent.KEYCODE_T, KeyEvent.META_CTRL_ON);

        // The Ctrl+T command should be routed to the main window, causing a new tab to be created
        // and the popup to be dismissed.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 0,
                "Popup should have closed after Ctrl+T was pressed and tab model has changed.");
    }

    @Test
    @LargeTest
    public void testTriggerUnpinnedActionFromExtensionsMenu() throws IOException {
        String extensionId = loadPopupExtension("extension", "Extension", "Action", "popup opened");

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Click on the extension item.
            waitForView(withText("Extension")).click();
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure the popup has opened.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");
    }

    @Test
    @LargeTest
    public void testTriggerPinnedActionFromExtensionsMenu() throws IOException {
        String extensionId = loadPopupExtension("extension", "Extension", "Action", "popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);
        waitForView(withContentDescription("Action"));

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            // Click on the extension item.
            waitForView(withText("Extension")).click();
            assertTrue(listener.waitUntilSatisfied());
        }

        // Ensure the popup has opened.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");
    }

    @Test
    @LargeTest
    // TODO(crbug.com/511895956): Re-enable this test.
    @DisableIf.Device(DeviceFormFactor.DESKTOP)
    public void testNewDialogDismissesExtensionsMenu() throws IOException {
        loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Open the extensions menu.
        waitForView(withId(R.id.extensions_menu_button)).click();

        // Show "Remove extension" dialog.
        waitForView(withId(R.id.extensions_menu_item_context_menu)).click();
        waitForView(withText("Remove from Chromium")).click();

        // The dialog should trigger dismiss on the extensions menu.
        waitForNoView(withId(R.id.extensions_menu_close_button));
    }

    @Test
    @LargeTest
    public void testNewDialogDismissesExtensionPopup() throws IOException, TimeoutException {
        String alphaId =
                loadPopupExtension(
                        "alpha", "Alpha Extension", "Alpha Action", "alpha popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, alphaId, true);
        waitForView(withContentDescription("Alpha Action"));

        // Click on Alpha and wait for it to open the popup.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("alpha popup opened")) {
            clickViewWithContentDescription("Alpha Action");
            assertTrue(listener.waitUntilSatisfied());
        }
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, alphaId) == 1,
                "Alpha popup did not open.");

        // Display alert with JavaScript asynchronously.
        WebContents webContents =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.getActivity().getActivityTab().getWebContents());
        ThreadUtils.runOnUiThread(
                () -> {
                    webContents.evaluateJavaScriptForTests("alert('JavaScript alert');", null);
                });

        // Wait for the dialog to appear and click OK.
        waitForView(withText("OK")).click();

        // Verify the extension popup was dismissed by the alert dialog.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, alphaId) == 0,
                "Alpha popup did not close.");
    }

    @Test
    @LargeTest
    @CommandLineFlags.Add({
        "in-product-help-demo-mode-choice=IPH_ExtensionsPinnedByDefault",
        "disable-user-education-rate-limiting"
    })
    @EnableFeatures({
        "ExtensionsPinnedByDefault",
        "kExtensionsPinnedByDefault",
        "IPH_ExtensionsPinnedByDefault"
    })
    public void testPinnedByDefaultIphShowsOnExtensionInstall() throws IOException {
        setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_PINNED_BY_DEFAULT_FEATURE);
        // Enable the pinned by default preference so that the IPH appears.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean("extensions.pinned_by_default", true));

        String extensionId = loadBasicExtension("extension1", "Test Extension", "Test Action");

        // Ensure the extension's icon is fully laid out by the RecyclerView so the IPH has an
        // anchor.
        waitForView(withContentDescription("Test Action"));

        // Trigger the install success UI which should trigger the IPH.
        ExtensionTestUtils.triggerInstallSuccessForTesting(mProfile, extensionId);

        // The post-install dialog blocks the IPH. Wait for it and click "Got it".
        waitForView(withText("Got it")).click();

        // Verify that the IPH bubble is displayed with the correct text in the popup window.
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        Espresso.onView(withText(R.string.extensions_pinned_by_default_iph_body))
                                .inRoot(
                                        RootMatchers.withDecorView(
                                                not(
                                                        Matchers.is(
                                                                mActivityTestRule
                                                                        .getActivity()
                                                                        .getWindow()
                                                                        .getDecorView()))))
                                .check(matches(isDisplayed()));
                        return true;
                    } catch (Exception | AssertionError e) {
                        return false;
                    }
                },
                "IPH bubble was not displayed in a popup");
    }

    @Test
    @LargeTest
    public void testClickingInsidePopupDoesNotDismiss() throws IOException {
        String extensionId = loadPopupExtension("extension", "Extension", "Action", "popup opened");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, extensionId, true);
        waitForView(withContentDescription("Action"));

        // Click on the action button to open the popup.
        try (ExtensionTestMessageListener listener =
                new ExtensionTestMessageListener("popup opened")) {
            clickViewWithContentDescription("Action");
            assertTrue(listener.waitUntilSatisfied());
        }

        // Verify the popup is open.
        CriteriaHelper.pollInstrumentationThread(
                () -> ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId) == 1,
                "Popup did not open");

        // Click in the middle of the popup's content view.
        onView(instanceOf(ContentView.class)).inRoot(isPlatformPopup()).perform(click());

        // Confirm that the popup is still open after being clicked.
        assertEquals(1, ExtensionTestUtils.getRenderFrameHostCount(mProfile, extensionId));
    }

    @Test
    @LargeTest
    public void testNtpOverrideConfirmationDialog() throws IOException {
        String extensionId = loadNtpOverrideExtension("ntp_ext", "NTP Override Extension");
        assertTrue(ExtensionTestUtils.isExtensionEnabled(mProfile, extensionId));

        // Load the new tab page in a new tab.
        mActivityTestRule.loadUrlInNewTab(UrlConstants.NTP_NON_NATIVE_URL);

        // Verify the NTP confirmation dialog appears with the extension message and buttons.
        waitForView(withText(containsString("NTP Override Extension")));
        waitForView(withText("Keep it"));
        waitForView(withText("Change it back"));

        // Click "Change it back" to revert settings and disable the extension.
        waitForView(withText("Change it back")).click();

        // Verify that the extension is disabled.
        CriteriaHelper.pollInstrumentationThread(
                () -> !ExtensionTestUtils.isExtensionEnabled(mProfile, extensionId),
                "Extension should have been disabled after clicking 'Change it back'");
    }

    @Test
    @LargeTest
    public void testExtensionsToolbarDimsOnInactiveWindow() throws IOException {
        AppHeaderUtils.setAppInDesktopWindowForTesting(true);
        MultiWindowUtils.getInstance().setIsInMultiWindowModeForTesting(true);

        String pinnedId = loadBasicExtension("pinned_ext", "Pinned Extension", "Pinned Action");
        ExtensionTestUtils.setExtensionActionVisible(mProfile, pinnedId, true);
        waitForView(withContentDescription("Pinned Action"));

        String url = mTestServer.getURL("/chrome/test/data/android/simple.html");
        String requestId =
                loadContentScriptExtension(
                        "request_ext", "Request Extension", "Request Action", url);
        ExtensionTestUtils.setWithholdHostPermissions(mProfile, requestId, true);
        mPage = mPage.loadWebPageProgrammatically(url);

        WebContents webContents =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> mActivityTestRule.getActivity().getActivityTab().getWebContents());
        ExtensionTestUtils.addHostAccessRequest(mProfile, webContents, requestId);
        waitForView(withId(R.id.extensions_request_access_button));

        float expectedDisabledAlpha =
                ThreadUtils.runOnUiThreadBlocking(
                        () ->
                                ValueUtils.getFloat(
                                        mActivityTestRule.getActivity().getResources(),
                                        org.chromium.ui.R.dimen.default_disabled_alpha));

        ColorStateList focusedMenuTint =
                ThreadUtils.runOnUiThreadBlocking(
                        () -> {
                            ListMenuButton menuButton =
                                    mActivityTestRule
                                            .getActivity()
                                            .findViewById(R.id.extensions_menu_button);
                            return menuButton.getImageTintList();
                        });

        CriteriaHelper.pollUiThread(
                () ->
                        areToolbarButtonsInExpectedFocusState(
                                "Pinned Action", 1.0f, focusedMenuTint, /* expectFocused= */ true));

        // Unfocus the window and verify action button, request access button, and menu button dim.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().onTopResumedActivityChanged(false));

        CriteriaHelper.pollUiThread(
                () ->
                        areToolbarButtonsInExpectedFocusState(
                                "Pinned Action",
                                expectedDisabledAlpha,
                                focusedMenuTint,
                                /* expectFocused= */ false));

        // Refocus the window and verify dimming clears.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().onTopResumedActivityChanged(true));

        CriteriaHelper.pollUiThread(
                () ->
                        areToolbarButtonsInExpectedFocusState(
                                "Pinned Action", 1.0f, focusedMenuTint, /* expectFocused= */ true));
    }

    private boolean areToolbarButtonsInExpectedFocusState(
            String actionDescription,
            float expectedActionAlpha,
            ColorStateList focusedMenuTint,
            boolean expectFocused) {
        View actionButton =
                findViewWithContentDescription(
                        mActivityTestRule
                                .getActivity()
                                .getWindow()
                                .getDecorView()
                                .findViewById(android.R.id.content),
                        actionDescription);
        TextView requestButton =
                mActivityTestRule.getActivity().findViewById(R.id.extensions_request_access_button);
        ListMenuButton menuButton =
                mActivityTestRule.getActivity().findViewById(R.id.extensions_menu_button);
        if (actionButton == null || requestButton == null || menuButton == null) {
            return false;
        }
        boolean actionAlphaMatches =
                Math.abs(actionButton.getAlpha() - expectedActionAlpha) < 0.01f;
        boolean menuTintMatchesFocus =
                java.util.Objects.equals(focusedMenuTint, menuButton.getImageTintList())
                        == expectFocused;
        boolean requestTintMatchesMenu =
                java.util.Objects.equals(
                        requestButton.getTextColors(), menuButton.getImageTintList());
        return actionAlphaMatches && menuTintMatchesFocus && requestTintMatchesMenu;
    }

    private void waitForPopupWindowFocus() {
        waitForView(
                ContentView.class,
                allOf(instanceOf(ContentView.class), hasFocus()),
                ViewElement.newOptions()
                        .rootSpec(
                                new RootSpec() {
                                    @Override
                                    public boolean matches(Root root) {
                                        return root.getDecorView().hasWindowFocus()
                                                && isPlatformPopup().matches(root);
                                    }
                                })
                        .build());
    }

    private Tracker setUpTestIphTracker(String featureName) {
        Tracker tracker = mock(Tracker.class);
        when(tracker.shouldTriggerHelpUi(anyString())).thenReturn(false);
        when(tracker.shouldTriggerHelpUi(eq(featureName))).thenReturn(true);
        when(tracker.wouldTriggerHelpUi(anyString())).thenReturn(false);
        when(tracker.wouldTriggerHelpUi(eq(featureName))).thenReturn(true);
        doAnswer(
                        invocation -> {
                            invocation.<Callback<Boolean>>getArgument(0).onResult(true);
                            return null;
                        })
                .when(tracker)
                .addOnInitializedCallback(any());
        TrackerFactory.setTrackerForTests(tracker);
        return tracker;
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphShowsOnEligibleSite() {
        Tracker tracker =
                setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        // Install a CWS extension with withheld host permissions for a non-matching host first,
        // and verify navigating to the test server does not trigger the IPH.
        String nonMatchingId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Other Extension", "*://other.example/*");
        mInstalledTestExtensions.add(nonMatchingId);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));
        verify(tracker, never())
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL));

        // Now install an eligible CWS extension matching the test server host and navigate.
        String extensionId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extensionId);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/google.html"));

        waitForManageSiteAccessIphShown("Sample Extension");
    }

    private void waitForManageSiteAccessIphShown(String extensionName) {
        String expectedText =
                mActivityTestRule
                        .getActivity()
                        .getString(R.string.extensions_manage_site_access_iph, extensionName);
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    try {
                        Espresso.onView(withText(expectedText))
                                .inRoot(
                                        RootMatchers.withDecorView(
                                                not(
                                                        Matchers.is(
                                                                mActivityTestRule
                                                                        .getActivity()
                                                                        .getWindow()
                                                                        .getDecorView()))))
                                .check(matches(isDisplayed()));
                        return true;
                    } catch (Exception | AssertionError e) {
                        return false;
                    }
                },
                "Manage Site Access IPH bubble was not displayed with expected text: "
                        + expectedText);
    }

    private void waitForManageSiteAccessIphDismissed() {
        CriteriaHelper.pollUiThread(
                () -> TextBubble.getTextBubbleSetForTesting().isEmpty(),
                "Manage Site Access IPH bubble should have been dismissed");
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphNotShownWhenMenuButtonUnpinned() {
        Tracker tracker =
                setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        // Unpin the extensions menu button so the anchor view is hidden.
        ThreadUtils.runOnUiThreadBlocking(
                () -> UserPrefs.get(mProfile).setBoolean(Pref.PIN_EXTENSIONS_MENU_BUTTON, false));
        waitForNoView(withId(R.id.extensions_menu_button));

        String extensionId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extensionId);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));

        verify(tracker, never())
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL));
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphNotShownWhenMenuOpen() {
        Tracker tracker =
                setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        String extensionId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extensionId);

        // Open the extensions menu before navigating to an eligible site.
        waitForView(withId(R.id.extensions_menu_button)).click();
        waitForView(withId(R.id.extensions_menu_close_button));

        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));

        // Confirm the menu remained open during navigation and the IPH was suppressed.
        waitForView(withId(R.id.extensions_menu_close_button));
        verify(tracker, never())
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL));

        waitForView(withId(R.id.extensions_menu_close_button)).click();
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphNotShownWhenWindowInactive() {
        Tracker tracker =
                setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        String extensionId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extensionId);

        // Unfocus the browser window and verify navigating to an eligible site does not trigger
        // the IPH.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().onTopResumedActivityChanged(false));
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));
        verify(tracker, never())
                .shouldTriggerHelpUi(
                        eq(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL));

        // Refocus the browser window and verify navigating to an eligible site now shows the IPH.
        ThreadUtils.runOnUiThreadBlocking(
                () -> mActivityTestRule.getActivity().onTopResumedActivityChanged(true));
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/google.html"));
        waitForManageSiteAccessIphShown("Sample Extension");
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphDismissedOnNavigationOrTabSwitch() {
        setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        String extensionId =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extensionId);

        String matchingUrl = mTestServer.getURL("/chrome/test/data/android/simple.html");
        String nonMatchingUrl =
                mTestServer.getURLWithHostName(
                        "localhost", "/chrome/test/data/android/google.html");

        // Show the IPH on a matching host, then navigate the tab to a non-matching host and verify
        // the bubble is explicitly dismissed.
        mPage = mPage.loadWebPageProgrammatically(matchingUrl);
        waitForManageSiteAccessIphShown("Sample Extension");

        mPage = mPage.loadWebPageProgrammatically(nonMatchingUrl);
        waitForManageSiteAccessIphDismissed();

        // Open a second tab on a matching host so the IPH shows, then switch back to the first tab
        // (on a non-matching host) and verify the bubble is explicitly dismissed.
        mActivityTestRule.loadUrlInNewTab(matchingUrl);
        waitForManageSiteAccessIphShown("Sample Extension");

        ThreadUtils.runOnUiThreadBlocking(
                () ->
                        TabModelUtils.setIndex(
                                mActivityTestRule.getActivity().getCurrentTabModel(), 0));
        waitForManageSiteAccessIphDismissed();
    }

    @Test
    @LargeTest
    @EnableFeatures({
        "ExtensionInstallSiteAccessOptions",
        "ExtensionsMenuAccessControl",
        "IPH_ExtensionsManageSiteAccessTutorial"
    })
    public void testManageSiteAccessIphDismissedOnExtensionRemovalOrCoordinatorDestroy() {
        setUpTestIphTracker(FeatureConstants.IPH_EXTENSIONS_MANAGE_SITE_ACCESS_TUTORIAL);

        String extension1Id =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension 1", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extension1Id);

        // Show the IPH, then disable the extension and verify the bubble is dismissed.
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));
        waitForManageSiteAccessIphShown("Sample Extension 1");

        ExtensionTestUtils.disableExtension(mProfile, extension1Id);
        waitForManageSiteAccessIphDismissed();

        // Re-enable the extension, show the IPH again, then uninstall the extension and verify the
        // bubble is dismissed.
        ExtensionTestUtils.enableExtension(mProfile, extension1Id);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/google.html"));
        waitForManageSiteAccessIphShown("Sample Extension 1");

        uninstallTestExtension(extension1Id);
        waitForManageSiteAccessIphDismissed();

        // Install a new eligible extension, show the IPH, then destroy
        // ExtensionsToolbarCoordinatorImpl and verify the bubble is dismissed.
        String extension2Id =
                ExtensionTestUtils.installWebstoreExtensionWithWithheldPermissions(
                        mProfile, "Sample Extension 2", "*://127.0.0.1/*");
        mInstalledTestExtensions.add(extension2Id);
        mPage =
                mPage.loadWebPageProgrammatically(
                        mTestServer.getURL("/chrome/test/data/android/simple.html"));
        waitForManageSiteAccessIphShown("Sample Extension 2");

        ThreadUtils.runOnUiThreadBlocking(
                () -> {
                    ExtensionsToolbarCoordinator coordinator =
                            mActivityTestRule
                                    .getActivity()
                                    .getToolbarManager()
                                    .getExtensionsToolbarCoordinator();
                    if (coordinator != null) {
                        coordinator.onFeatureRemoved();
                    }
                });
        waitForManageSiteAccessIphDismissed();
    }
}
