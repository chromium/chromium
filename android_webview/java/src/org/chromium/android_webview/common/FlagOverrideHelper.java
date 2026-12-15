// Copyright 2019 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.android_webview.common;

import android.text.TextUtils;

import androidx.annotation.VisibleForTesting;

import org.chromium.base.CommandLine;
import org.chromium.build.annotations.NullMarked;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * Helper class to apply multiple features/flags to the global CommandLine singleton. This class and
 * its static methods assume the CommandLine has already been initialized.
 */
@NullMarked
public class FlagOverrideHelper {
    private final Map<String, Flag> mFlagMap = new HashMap<>();

    public FlagOverrideHelper(Flag[] flagList) {
        for (Flag flag : flagList) {
            mFlagMap.put(flag.getName(), flag);
        }
    }

    @VisibleForTesting
    public static List<String> getCommaDelimitedSwitchValue(String name) {
        String value = CommandLine.getInstance().getSwitchValue(name);
        return value != null ? Arrays.asList(value.split(",")) : Collections.emptyList();
    }

    @VisibleForTesting
    public static void setCommaDelimitedSwitchValue(String name, List<String> value) {
        if (value.isEmpty()) {
            CommandLine.getInstance().removeSwitch(name);
        } else {
            CommandLine.getInstance().appendSwitchWithValue(name, TextUtils.join(",", value));
        }
    }

    /**
     * Apply the flag overrides specified in {@code overrides} and the param overrides specified in
     * {@code params} to the {@link CommandLine} singleton. The flag names in {@code overrides} must
     * have been already declared in the {@code flagList} passed to this instance's constructor.
     *
     * @param overrides a Map of flag names to override state (enabled or disabled).
     * @param params a Map of {@code "FlagName:ParamName"} keys to override values.
     */
    public void applyFlagOverrides(Map<String, Boolean> overrides, Map<String, String> params) {
        Map<String, List<String>> enabledFeatures = new HashMap<>();
        Set<String> disabledFeatures = new HashSet<>();

        populateEnabledFeatures(enabledFeatures, getCommaDelimitedSwitchValue("enable-features"));
        disabledFeatures.addAll(getCommaDelimitedSwitchValue("disable-features"));

        for (Map.Entry<String, Boolean> entry : overrides.entrySet()) {
            Flag flag = getFlagForName(entry.getKey());
            boolean enabled = entry.getValue();

            if (flag.isBaseFeature()) {
                enabledFeatures
                        .keySet()
                        .removeIf(key -> extractFeatureName(key).equals(flag.getName()));
                disabledFeatures.removeIf(f -> extractFeatureName(f).equals(flag.getName()));
                if (enabled) {
                    addFeatureParamOverridesForFlag(flag, params, enabledFeatures);
                } else {
                    disabledFeatures.add(flag.getName());
                }
            } else {
                if (enabled && flag.getEnabledStateValue() != null) {
                    CommandLine.getInstance()
                            .appendSwitchWithValue(flag.getName(), flag.getEnabledStateValue());
                } else if (enabled) {
                    CommandLine.getInstance().appendSwitch(flag.getName());
                } else {
                    CommandLine.getInstance().removeSwitch(flag.getName());
                }
            }
        }

        List<String> enabledArgs = convertFeaturesToCommandLine(enabledFeatures);
        setCommaDelimitedSwitchValue("enable-features", enabledArgs);
        setCommaDelimitedSwitchValue("disable-features", new ArrayList<>(disabledFeatures));
    }

    private static void populateEnabledFeatures(
            Map<String, List<String>> enabled, List<String> args) {
        for (String entry : args) {
            String[] pair = entry.split(":", 2);
            if (pair.length < 2 || pair[1].isEmpty()) {
                enabled.put(pair[0], Collections.emptyList());
                continue;
            }
            enabled.put(pair[0], Arrays.asList(pair[1].split("/", -1)));
        }
    }

    private static String extractFeatureName(String featureSpec) {
        int dotIndex = featureSpec.indexOf('.');
        if (dotIndex != -1) {
            featureSpec = featureSpec.substring(0, dotIndex);
        }
        int studyIndex = featureSpec.indexOf('<');
        if (studyIndex != -1) {
            featureSpec = featureSpec.substring(0, studyIndex);
        }
        if (featureSpec.startsWith("*")) {
            featureSpec = featureSpec.substring(1);
        }
        return featureSpec;
    }

    private static void addFeatureParamOverridesForFlag(
            Flag flag, Map<String, String> paramOverrides, Map<String, List<String>> enabled) {
        if (!flag.hasParameters()) {
            enabled.put(flag.getName(), Collections.emptyList());
            return;
        }

        List<String> paramValues = new ArrayList<>();
        List<Flag.Param> parameters = flag.getParameters();
        for (Flag.Param param : parameters) {
            String key = flag.getName() + ":" + param.name;
            String value = paramOverrides.get(key);
            String selectedValue =
                    (value != null && Arrays.asList(param.options).contains(value))
                            ? value
                            : param.options[0];
            paramValues.add(escapeFeatureParam(param.name));
            paramValues.add(escapeFeatureParam(selectedValue));
        }
        enabled.put(flag.getName(), paramValues);
    }

    // Percent-encodes characters that act as delimiters in `--enable-features` (`%:/.,*<`),
    // matching `base::FeatureList::InitFromCommandLine()` so native `base::UnescapeValue()` decodes
    // them back losslessly.
    private static String escapeFeatureParam(String value) {
        return value.replace("%", "%25")
                .replace(":", "%3A")
                .replace("/", "%2F")
                .replace(".", "%2E")
                .replace(",", "%2C")
                .replace("*", "%2A")
                .replace("<", "%3C");
    }

    /**
     * Converts the map representation of enabled features and their parameters into the format
     * expected by the {@code --enable-features} command-line switch.
     *
     * <p>For example, converts a map containing:
     *
     * <p>{@code "FeatureA" -> ["param1", "val1", "param2", "val2"] "FeatureB" -> []}
     *
     * <p>into a list of command-line feature strings:
     *
     * <p>{@code ["FeatureA:param1/val1/param2/val2", "FeatureB"]}
     */
    private static List<String> convertFeaturesToCommandLine(
            Map<String, List<String>> enabledFeatures) {
        List<String> args = new ArrayList<>();
        for (Map.Entry<String, List<String>> entry : enabledFeatures.entrySet()) {
            if (entry.getValue().isEmpty()) {
                args.add(entry.getKey());
            } else {
                args.add(entry.getKey() + ":" + TextUtils.join("/", entry.getValue()));
            }
        }
        return args;
    }

    /**
     * Apply the flag overrides specified in {@code overrides} to the {@link CommandLine} singleton.
     *
     * @param overrides a Map of flag names to override state (enabled or disabled).
     */
    public void applyFlagOverrides(Map<String, Boolean> overrides) {
        Set<String> enabledFeatures = new HashSet<>();
        Set<String> disabledFeatures = new HashSet<>();
        enabledFeatures.addAll(getCommaDelimitedSwitchValue("enable-features"));
        disabledFeatures.addAll(getCommaDelimitedSwitchValue("disable-features"));

        for (Map.Entry<String, Boolean> entry : overrides.entrySet()) {
            Flag flag = getFlagForName(entry.getKey());
            boolean enabled = entry.getValue();
            if (flag.isBaseFeature()) {
                if (enabled) {
                    enabledFeatures.add(flag.getName());
                    disabledFeatures.remove(flag.getName());
                } else {
                    enabledFeatures.remove(flag.getName());
                    disabledFeatures.add(flag.getName());
                }
            } else {
                if (enabled && flag.getEnabledStateValue() != null) {
                    CommandLine.getInstance()
                            .appendSwitchWithValue(flag.getName(), flag.getEnabledStateValue());
                } else if (enabled) {
                    CommandLine.getInstance().appendSwitch(flag.getName());
                } else {
                    CommandLine.getInstance().removeSwitch(flag.getName());
                }
            }
        }

        setCommaDelimitedSwitchValue("enable-features", new ArrayList<>(enabledFeatures));
        setCommaDelimitedSwitchValue("disable-features", new ArrayList<>(disabledFeatures));
    }

    /**
     * Fetches a {@link Flag} corresponding to {@code name}, based on the Flag array passed to the
     * constructor.
     *
     * @param name the name of the {@link Flag} to look up.
     * @return the desired {@link Flag}.
     * @throws RuntimeException if this cannot find {@code name} in the list.
     */
    public Flag getFlagForName(String name) {
        if (mFlagMap.containsKey(name)) {
            return mFlagMap.get(name);
        }
        // This should not be reached.
        throw new RuntimeException("Unable to find flag '" + name + "' in the list.");
    }
}
