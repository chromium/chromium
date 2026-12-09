// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.chrome.browser.multidisplay;

import android.app.UiAutomation;
import android.content.Context;
import android.hardware.display.DisplayManager;
import android.os.ParcelFileDescriptor;
import android.view.Display;

import androidx.test.platform.app.InstrumentationRegistry;

import org.chromium.base.ContextUtils;
import org.chromium.base.test.util.CriteriaHelper;
import org.chromium.base.test.util.CriteriaNotSatisfiedException;
import org.chromium.build.annotations.Nullable;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.UncheckedIOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Collections;
import java.util.List;
import java.util.Objects;

/**
 * Utilities for the tests of {@code SimulatedDisplayRule}. They read and change device state with
 * their own shell commands and platform calls, independently of the rule, so that the tests do not
 * check the rule against itself.
 */
final class SimulatedDisplayRuleTestUtils {
    static final String OVERLAY_SETTING = "overlay_display_devices";
    static final String MIRROR_SETTING = "mirror_built_in_display";
    static final String TOPOLOGY_SETTING = "include_default_display_in_topology";
    static final String BROWSER_ROLE = "android.app.role.BROWSER";
    private static final String OVERLAY_DISPLAY_NAME_PREFIX = "Overlay #";
    private static final String DESK_COMMAND = "wm shell desktopmode ";

    /** Everything the rule may change, captured at one moment. */
    static final class Snapshot {
        final @Nullable String mOverlaySetting;
        final @Nullable String mMirrorSetting;
        final @Nullable String mTopologySetting;
        final String mRoleHolder;
        final List<Integer> mDefaultDisplayDeskIds;

        Snapshot() {
            mOverlaySetting = getGlobalSetting(OVERLAY_SETTING);
            mMirrorSetting = getSecureSetting(MIRROR_SETTING);
            mTopologySetting = getSecureSetting(TOPOLOGY_SETTING);
            mRoleHolder = getRoleHolder();
            mDefaultDisplayDeskIds = getDeskIds(Display.DEFAULT_DISPLAY);
        }

        @Override
        public boolean equals(@Nullable Object other) {
            if (!(other instanceof Snapshot)) return false;
            Snapshot that = (Snapshot) other;
            return Objects.equals(mOverlaySetting, that.mOverlaySetting)
                    && Objects.equals(mMirrorSetting, that.mMirrorSetting)
                    && Objects.equals(mTopologySetting, that.mTopologySetting)
                    && mRoleHolder.equals(that.mRoleHolder)
                    && mDefaultDisplayDeskIds.equals(that.mDefaultDisplayDeskIds);
        }

        @Override
        public int hashCode() {
            return Objects.hash(
                    mOverlaySetting,
                    mMirrorSetting,
                    mTopologySetting,
                    mRoleHolder,
                    mDefaultDisplayDeskIds);
        }

        @Override
        public String toString() {
            return "{overlay="
                    + mOverlaySetting
                    + ", mirror="
                    + mMirrorSetting
                    + ", topology="
                    + mTopologySetting
                    + ", roleHolder="
                    + mRoleHolder
                    + ", defaultDisplayDeskIds="
                    + mDefaultDisplayDeskIds
                    + "}";
        }
    }

    private SimulatedDisplayRuleTestUtils() {}

    /**
     * Runs {@code command} on the device through {@link UiAutomation#executeShellCommand}, blocks
     * until it closes stdout (normally when it exits), and returns its stdout with surrounding
     * whitespace removed. There is no timeout.
     *
     * <p>Only stdout comes back, so a caller that needs to know whether a command worked reads the
     * state back afterwards. The command is split on whitespace and not passed through a shell, so
     * shell arguments must not be quoted and cannot contain spaces.
     */
    static String shell(String command) {
        UiAutomation uiAutomation = InstrumentationRegistry.getInstrumentation().getUiAutomation();
        ParcelFileDescriptor descriptor = uiAutomation.executeShellCommand(command);
        try (InputStream in = new ParcelFileDescriptor.AutoCloseInputStream(descriptor)) {
            ByteArrayOutputStream out = new ByteArrayOutputStream();
            byte[] buffer = new byte[4096];
            int count;
            while ((count = in.read(buffer)) != -1) {
                out.write(buffer, 0, count);
            }
            return out.toString(StandardCharsets.UTF_8.name()).trim();
        } catch (IOException e) {
            throw new UncheckedIOException("Failed to read the output of: " + command, e);
        }
    }

    static int getCurrentUser() {
        return Integer.parseInt(shell("am get-current-user"));
    }

    static String getAppPackage() {
        return InstrumentationRegistry.getInstrumentation().getTargetContext().getPackageName();
    }

    static @Nullable String getGlobalSetting(String name) {
        return toValue(shell("settings get global " + name));
    }

    static @Nullable String getSecureSetting(String name) {
        return toValue(shell("settings get --user " + getCurrentUser() + " secure " + name));
    }

    /** The browser role holder for the current user, or empty if nobody holds the role. */
    static String getRoleHolder() {
        return shell("cmd role get-role-holders --user " + getCurrentUser() + " " + BROWSER_ROLE);
    }

    /** The desk ids WM Shell lists on {@code displayId}, sorted. Empty if it lists none. */
    static List<Integer> getDeskIds(int displayId) {
        String output = shell(DESK_COMMAND + "getDeskIds " + displayId);
        List<Integer> ids = new ArrayList<>();
        for (String id : output.split("[,\\s]+")) {
            if (!id.isEmpty()) ids.add(Integer.parseInt(id));
        }
        Collections.sort(ids);
        return ids;
    }

    static void addRoleHolder(String packageName) {
        shell(
                "cmd role add-role-holder --user "
                        + getCurrentUser()
                        + " "
                        + BROWSER_ROLE
                        + " "
                        + packageName
                        + " 1");
    }

    static void removeRoleHolder(String packageName) {
        shell(
                "cmd role remove-role-holder --user "
                        + getCurrentUser()
                        + " "
                        + BROWSER_ROLE
                        + " "
                        + packageName
                        + " 1");
    }

    static DisplayManager getDisplayManager() {
        Context context = ContextUtils.getApplicationContext();
        return context.getSystemService(DisplayManager.class);
    }

    /** The overlay displays that {@link DisplayManager} reports. */
    static List<Display> getOverlayDisplays() {
        List<Display> displays = new ArrayList<>();
        for (Display display : getDisplayManager().getDisplays()) {
            if (display.getName().startsWith(OVERLAY_DISPLAY_NAME_PREFIX)) displays.add(display);
        }
        return displays;
    }

    /** The density of {@code display}, as a context on it reports. */
    static int getDensityDpi(Display display) {
        return ContextUtils.getApplicationContext()
                .createDisplayContext(display)
                .getResources()
                .getConfiguration()
                .densityDpi;
    }

    /** Waits until {@link #getOverlayDisplays} has {@code count} entries. */
    static void waitForOverlayDisplayCount(int count) {
        CriteriaHelper.pollInstrumentationThread(
                () -> {
                    List<Display> displays = getOverlayDisplays();
                    if (displays.size() != count) {
                        throw new CriteriaNotSatisfiedException(
                                "Expected " + count + " overlay displays, found " + displays);
                    }
                });
    }

    private static @Nullable String toValue(String output) {
        return "null".equals(output) ? null : output;
    }
}
