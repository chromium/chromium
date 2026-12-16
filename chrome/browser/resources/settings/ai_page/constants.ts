// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

// These values must stay in sync with
// optimization_guide::prefs::FeatureOptInState in
// components/optimization_guide/core/feature_registry/feature_keys.h.
export enum FeatureOptInState {
  NOT_INITIALIZED = 0,
  ENABLED = 1,
  DISABLED = 2,
}

// LINT.IfChange(ModelExecutionEnterprisePolicyValue)
export enum ModelExecutionEnterprisePolicyValue {
  ALLOW = 0,
  ALLOW_WITHOUT_LOGGING = 1,
  DISABLE = 2,
}
// LINT.ThenChange(/components/optimization_guide/core/feature_registry/enterprise_policy_registry.h:EnterprisePolicyValue)

export enum ChromeSuggestionsSettingsValue {
  ENABLED = 0,
  DISABLED = 1,
}

// LINT.IfChange(GlicAssistantSelection)
export enum GlicAssistantSelection {
  AUTO = 0,
  CONSUMER = 1,
  ENTERPRISE = 2,
}
// LINT.ThenChange(//chrome/browser/glic/glic_pref_names.h:AssistantSelection)


// Exporting pref names so that they can be referenced by tests.
export enum SettingsAiPageFeaturePrefName {
  COMPOSE = 'optimization_guide.compose_setting_state',
  AUTOFILL_AI = 'autofill.autofill_ai.opt_in_status',
  CONTEXTUAL_CUEING = 'optimization_guide.contextual_cueing_setting_state',
}

// Exporting enterprise pref names so that they can be referenced by tests.
export enum AiEnterpriseFeaturePrefName {
  COMPOSE =
      'optimization_guide.model_execution.compose_enterprise_policy_allowed',
  AUTOFILL_AI =
      'optimization_guide.model_execution.autofill_prediction_improvements_enterprise_policy_allowed',
  CONTEXTUAL_CUEING = 'contextual_cueing.chrome_suggestions_settings',
}

export enum AiPageActions {
  COMPOSE_LEARN_MORE_CLICKED = 'Settings.AiPage.Compose.LearnMoreClicked',
  COMPOSE_PROACTIVE_NUDGE_ENABLED =
      'Settings.AiPage.Compose.ProactiveNudgeEnabled',
  COMPOSE_PROACTIVE_NUDGE_DISABLED =
      'Settings.AiPage.Compose.ProactiveNudgeDisabled',
  GLIC_COLLAPSED_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicCollapsed.LearnMoreClicked',
  GLIC_SHORTCUTS_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.LearnMoreClicked',
  GLIC_SHORTCUTS_LAUNCHER_TOGGLE_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.LauncherToggleLearnMoreClicked',
  GLIC_SHORTCUTS_LOCATION_TOGGLE_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.LocationToggleLearnMoreClicked',
  GLIC_SHORTCUTS_TAB_ACCESS_TOGGLE_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.TabAccessToggleLearnMoreClicked',
  GLIC_SHORTCUTS_DEFAULT_TAB_ACCESS_TOGGLE_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.DefaultTabAccessToggleLearnMoreClicked',
  GLIC_SHORTCUTS_WEB_ACTUATION_TOGGLE_LEARN_MORE_CLICKED =
      'Settings.AiPage.GlicShortcuts.WebActuationToggleLearnMoreClicked',
  AI_SUGGESTIONS_ENABLED = 'Settings.AiPage.AiSuggestions.Enabled',
  AI_SUGGESTIONS_DISABLED = 'Settings.AiPage.AiSuggestions.Disabled',
  AI_SUGGESTIONS_LEARN_MORE_CLICKED =
      'Settings.AiPage.AiSuggestions.LearnMoreClicked',
  AI_SUGGESTIONS_SYNC_SETTINGS_CLICKED =
      'Settings.AiPage.AiSuggestions.SyncSettingsClicked',
  INLINE_CUE_MENU_CLICK = 'Settings.AiPage.InlineCueMenuEntryPointClick',
}
