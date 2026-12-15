// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

package org.chromium.components.contextual_search;

import com.google.protobuf.InvalidProtocolBufferException;

import org.jni_zero.CalledByNative;
import org.jni_zero.JNINamespace;
import org.jni_zero.JniType;

import org.chromium.base.Log;
import org.chromium.build.annotations.NullMarked;
import org.chromium.build.annotations.Nullable;
import org.chromium.components.omnibox.AimModelsProtoIntDef.ModelMode;
import org.chromium.components.omnibox.InputSourceProtoIntDef.InputSource;
import org.chromium.components.omnibox.InputTypeConfigProto.InputTypeConfig;
import org.chromium.components.omnibox.ModelConfigProto.ModelConfig;
import org.chromium.components.omnibox.SectionConfigProto.SectionConfig;
import org.chromium.components.omnibox.ToolConfigProto.ToolConfig;
import org.chromium.components.omnibox.ToolModeProtoIntDef.ToolMode;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collections;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * A Java side copy of the same named object in C++. Separated from the model object, this is a
 * constant snapshot of state, and is to be replaced and not updated. Represents allowed, disabled,
 * and active tools, models, and inputs. Allows a data driven approach for the UI to dynamically
 * update instead of locally hard coded rules.
 */
@JNINamespace("contextual_search")
@NullMarked
public class InputState {
    private static final String TAG = "InputState";

    public final String hintText;
    public final List<Integer> allowedInputTypes;
    public final List<Integer> disabledInputTypes;
    public final int maxTotalInputs;
    public final Map<Integer, Integer> maxInputsByType;
    public final @ToolMode int activeTool;
    public final List<@ToolMode Integer> allowedTools;
    public final List<@ToolMode Integer> disabledTools;
    public final boolean imageGenUploadActive;
    public final @ModelMode int activeModel;
    public final @ModelMode int defaultModel;
    public final List<@ModelMode Integer> allowedModels;
    public final List<@ModelMode Integer> disabledModels;

    /**
     * Whether the query will go to AI Mode rather than the Search results page. Always true unless
     * the surface opted in to dynamic AIM fulfillment.
     */
    public final boolean willFulfillInAim;

    // Raw buffers and parsed lazy fields must be kept mutually exclusive.
    private byte @Nullable [][] mRawInputTypeConfigs;
    private byte @Nullable [][] mRawToolConfigs;
    private byte @Nullable [] mRawToolsSectionConfig;
    private byte @Nullable [][] mRawModelConfigs;
    private byte @Nullable [] mRawModelSectionConfig;

    private @Nullable List<InputTypeConfig> mLazyInputTypeConfigs;
    private @Nullable List<ToolConfig> mLazyToolConfigs;
    private @Nullable SectionConfig mLazyToolsSectionConfig;
    private @Nullable List<ModelConfig> mLazyModelConfigs;
    private @Nullable SectionConfig mLazyModelSectionConfig;

    // Use the inner Builder class to construct instances of InputState.
    @CalledByNative
    InputState(
            @JniType("std::string") String hintText,
            @JniType("std::vector<omnibox::InputType>") int[] allowedInputTypes,
            @JniType("std::vector<omnibox::InputType>") int[] disabledInputTypes,
            int maxTotalInputs,
            @JniType("std::map<omnibox::InputType, int>") Map<Integer, Integer> maxInputsByType,
            @JniType("std::vector<std::string>") byte @Nullable [][] inputTypeConfigs,
            @JniType("omnibox::ToolKey") @ToolMode int activeTool,
            @JniType("std::vector<omnibox::ToolKey>") @ToolMode int[] allowedTools,
            @JniType("std::vector<omnibox::ToolKey>") @ToolMode int[] disabledTools,
            boolean imageGenUploadActive,
            @JniType("std::vector<std::string>") byte @Nullable [][] toolConfigs,
            @JniType("std::vector<uint8_t>") byte @Nullable [] toolsSectionConfig,
            @JniType("omnibox::ModelKey") @ModelMode int activeModel,
            @JniType("omnibox::ModelKey") @ModelMode int defaultModel,
            @JniType("std::vector<omnibox::ModelKey>") @ModelMode int[] allowedModels,
            @JniType("std::vector<omnibox::ModelKey>") @ModelMode int[] disabledModels,
            @JniType("std::vector<std::string>") byte @Nullable [][] modelConfigs,
            @JniType("std::vector<uint8_t>") byte @Nullable [] modelSectionConfig,
            boolean willFulfillInAim) {
        this.hintText = hintText;

        this.allowedInputTypes = toList(allowedInputTypes);
        this.disabledInputTypes = toList(disabledInputTypes);
        this.maxTotalInputs = maxTotalInputs;
        this.maxInputsByType = Collections.unmodifiableMap(maxInputsByType);
        this.mRawInputTypeConfigs = inputTypeConfigs;

        this.activeTool = activeTool;
        this.allowedTools = toList(allowedTools);
        this.disabledTools = toList(disabledTools);
        this.imageGenUploadActive = imageGenUploadActive;
        this.mRawToolConfigs = toolConfigs;
        this.mRawToolsSectionConfig = toolsSectionConfig;

        this.activeModel = activeModel;
        this.defaultModel = defaultModel;
        this.allowedModels = toList(allowedModels);
        this.disabledModels = toList(disabledModels);
        this.mRawModelConfigs = modelConfigs;
        this.mRawModelSectionConfig = modelSectionConfig;

        this.willFulfillInAim = willFulfillInAim;
    }

    public List<InputTypeConfig> getInputTypeConfigs() {
        if (mLazyInputTypeConfigs == null) {
            mLazyInputTypeConfigs = parseInputTypeConfigs(mRawInputTypeConfigs);
            mRawInputTypeConfigs = null;
        }
        return mLazyInputTypeConfigs;
    }

    /** Returns the {@link InputTypeConfig} matching {@code inputSource}, or null if absent. */
    public @Nullable InputTypeConfig getInputTypeConfig(@InputSource int inputSource) {
        // Index directly to avoid UnmodifiableList iterator allocations on each lookup.
        List<InputTypeConfig> configs = getInputTypeConfigs();
        for (int i = 0, size = configs.size(); i < size; i++) {
            InputTypeConfig config = configs.get(i);
            if (config.getInputSourceValue() == inputSource) {
                return config;
            }
        }
        return null;
    }

    public List<ToolConfig> getToolConfigs() {
        if (mLazyToolConfigs == null) {
            mLazyToolConfigs = parseToolConfigs(mRawToolConfigs);
            mRawToolConfigs = null;
        }
        return mLazyToolConfigs;
    }

    /** Returns the {@link ToolConfig} matching {@code toolMode}, or null if absent. */
    public @Nullable ToolConfig getToolConfig(@ToolMode int toolMode) {
        List<ToolConfig> configs = getToolConfigs();
        for (int i = 0, size = configs.size(); i < size; i++) {
            ToolConfig config = configs.get(i);
            if (config.getToolValue() == toolMode) {
                return config;
            }
        }
        return null;
    }

    public SectionConfig getToolsSectionConfig() {
        if (mLazyToolsSectionConfig == null) {
            mLazyToolsSectionConfig = parseSectionConfig(mRawToolsSectionConfig);
            mRawToolsSectionConfig = null;
        }
        return mLazyToolsSectionConfig;
    }

    public List<ModelConfig> getModelConfigs() {
        if (mLazyModelConfigs == null) {
            mLazyModelConfigs = parseModelConfigs(mRawModelConfigs);
            mRawModelConfigs = null;
        }
        return mLazyModelConfigs;
    }

    /** Returns the {@link ModelConfig} matching {@code modelMode}, or null if absent. */
    public @Nullable ModelConfig getModelConfig(@ModelMode int modelMode) {
        List<ModelConfig> configs = getModelConfigs();
        for (int i = 0, size = configs.size(); i < size; i++) {
            ModelConfig config = configs.get(i);
            if (config.getModelValue() == modelMode) {
                return config;
            }
        }
        return null;
    }

    public SectionConfig getModelSectionConfig() {
        if (mLazyModelSectionConfig == null) {
            mLazyModelSectionConfig = parseSectionConfig(mRawModelSectionConfig);
            mRawModelSectionConfig = null;
        }
        return mLazyModelSectionConfig;
    }

    @Override
    public boolean equals(@Nullable Object o) {
        if (this == o) return true;
        if (!(o instanceof InputState)) return false;
        InputState that = (InputState) o;
        return maxTotalInputs == that.maxTotalInputs
                && activeTool == that.activeTool
                && imageGenUploadActive == that.imageGenUploadActive
                && activeModel == that.activeModel
                && defaultModel == that.defaultModel
                && willFulfillInAim == that.willFulfillInAim
                && Objects.equals(hintText, that.hintText)
                && Objects.equals(allowedInputTypes, that.allowedInputTypes)
                && Objects.equals(disabledInputTypes, that.disabledInputTypes)
                && Objects.equals(maxInputsByType, that.maxInputsByType)
                && Objects.equals(allowedTools, that.allowedTools)
                && Objects.equals(disabledTools, that.disabledTools)
                && Objects.equals(allowedModels, that.allowedModels)
                && Objects.equals(disabledModels, that.disabledModels)
                && inputTypeConfigsEqual(that)
                && toolConfigsEqual(that)
                && toolsSectionConfigEqual(that)
                && modelConfigsEqual(that)
                && modelSectionConfigEqual(that);
    }

    // Compare raw byte buffers when both snapshots are unparsed to avoid eager proto parsing.
    // Parsed configs clear their raw buffers to null, so both lazy fields must still be null.
    private boolean inputTypeConfigsEqual(InputState that) {
        if (mLazyInputTypeConfigs == null
                && that.mLazyInputTypeConfigs == null
                && Arrays.deepEquals(mRawInputTypeConfigs, that.mRawInputTypeConfigs)) {
            return true;
        }
        return Objects.equals(getInputTypeConfigs(), that.getInputTypeConfigs());
    }

    private boolean toolConfigsEqual(InputState that) {
        if (mLazyToolConfigs == null
                && that.mLazyToolConfigs == null
                && Arrays.deepEquals(mRawToolConfigs, that.mRawToolConfigs)) {
            return true;
        }
        return Objects.equals(getToolConfigs(), that.getToolConfigs());
    }

    private boolean toolsSectionConfigEqual(InputState that) {
        if (mLazyToolsSectionConfig == null
                && that.mLazyToolsSectionConfig == null
                && Arrays.equals(mRawToolsSectionConfig, that.mRawToolsSectionConfig)) {
            return true;
        }
        return Objects.equals(getToolsSectionConfig(), that.getToolsSectionConfig());
    }

    private boolean modelConfigsEqual(InputState that) {
        if (mLazyModelConfigs == null
                && that.mLazyModelConfigs == null
                && Arrays.deepEquals(mRawModelConfigs, that.mRawModelConfigs)) {
            return true;
        }
        return Objects.equals(getModelConfigs(), that.getModelConfigs());
    }

    private boolean modelSectionConfigEqual(InputState that) {
        if (mLazyModelSectionConfig == null
                && that.mLazyModelSectionConfig == null
                && Arrays.equals(mRawModelSectionConfig, that.mRawModelSectionConfig)) {
            return true;
        }
        return Objects.equals(getModelSectionConfig(), that.getModelSectionConfig());
    }

    @Override
    public int hashCode() {
        return Objects.hash(
                hintText,
                maxTotalInputs,
                allowedInputTypes,
                disabledInputTypes,
                maxInputsByType,
                getInputTypeConfigs(),
                activeTool,
                allowedTools,
                disabledTools,
                imageGenUploadActive,
                getToolConfigs(),
                getToolsSectionConfig(),
                activeModel,
                defaultModel,
                allowedModels,
                disabledModels,
                getModelConfigs(),
                getModelSectionConfig(),
                willFulfillInAim);
    }

    /**
     * @param toolMode The tool mode to check.
     * @return Whether the tool should be visible in the UI.
     */
    public boolean isToolVisible(@ToolMode int toolMode) {
        return activeTool == toolMode || allowedTools.contains(toolMode);
    }

    /**
     * @param toolMode The tool mode to check.
     * @return Whether the tool should be enabled in the UI.
     */
    public boolean isToolEnabled(@ToolMode int toolMode) {
        return activeTool == toolMode
                || (allowedTools.contains(toolMode) && !disabledTools.contains(toolMode));
    }

    /** Returns whether the image gen tool should be visible, by checking both tool modes. */
    public boolean isImageGenToolVisible() {
        return isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN)
                || isToolVisible(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD);
    }

    /** Returns whether the image gen tool should be enabled, by checking both tool modes. */
    public boolean isImageGenToolEnabled() {
        return isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN)
                || isToolEnabled(ToolMode.TOOL_MODE_IMAGE_GEN_UPLOAD);
    }

    /**
     * @param modelMode The model mode to check.
     * @return Whether the model should be visible in the UI.
     */
    public boolean isModelVisible(@ModelMode int modelMode) {
        return activeModel == modelMode || allowedModels.contains(modelMode);
    }

    /**
     * @param modelMode The model mode to check.
     * @return Whether the model should be enabled in the UI.
     */
    public boolean isModelEnabled(@ModelMode int modelMode) {
        return activeModel == modelMode
                || (allowedModels.contains(modelMode) && !disabledModels.contains(modelMode));
    }

    private static List<Integer> toList(int @Nullable [] array) {
        if (array == null) return Collections.emptyList();
        List<Integer> list = new ArrayList<>(array.length);
        for (int v : array) list.add(v);
        return Collections.unmodifiableList(list);
    }

    private static List<InputTypeConfig> parseInputTypeConfigs(byte @Nullable [][] configs) {
        if (configs == null) return Collections.emptyList();
        List<InputTypeConfig> result = new ArrayList<>(configs.length);
        for (byte[] config : configs) {
            if (config == null) continue;
            try {
                result.add(InputTypeConfig.parseFrom(config));
            } catch (InvalidProtocolBufferException e) {
                Log.e(TAG, "Failed to parse InputTypeConfig", e);
            }
        }
        return Collections.unmodifiableList(result);
    }

    private static List<ToolConfig> parseToolConfigs(byte @Nullable [][] configs) {
        if (configs == null) return Collections.emptyList();
        List<ToolConfig> result = new ArrayList<>(configs.length);
        for (byte[] config : configs) {
            if (config == null) continue;
            try {
                result.add(ToolConfig.parseFrom(config));
            } catch (InvalidProtocolBufferException e) {
                Log.e(TAG, "Failed to parse ToolConfig", e);
            }
        }
        return Collections.unmodifiableList(result);
    }

    private static List<ModelConfig> parseModelConfigs(byte @Nullable [][] configs) {
        if (configs == null) return Collections.emptyList();
        List<ModelConfig> result = new ArrayList<>(configs.length);
        for (byte[] config : configs) {
            if (config == null) continue;
            try {
                result.add(ModelConfig.parseFrom(config));
            } catch (InvalidProtocolBufferException e) {
                Log.e(TAG, "Failed to parse ModelConfig", e);
            }
        }
        return Collections.unmodifiableList(result);
    }

    private static SectionConfig parseSectionConfig(byte @Nullable [] config) {
        if (config == null) return SectionConfig.getDefaultInstance();
        try {
            return SectionConfig.parseFrom(config);
        } catch (InvalidProtocolBufferException e) {
            Log.e(TAG, "Failed to parse SectionConfig", e);
            return SectionConfig.getDefaultInstance();
        }
    }
}
