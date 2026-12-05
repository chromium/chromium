// Copyright 2026 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/enum_set.h"
#include "base/run_loop.h"
#include "base/strings/strcat.h"
#include "base/test/run_until.h"
#include "base/test/scoped_feature_list.h"
#include "base/test/test_future.h"
#include "chrome/browser/actor/actor_keyed_service.h"
#include "chrome/browser/actor/actor_surface_registry.h"
#include "chrome/browser/browser_process.h"
#include "chrome/browser/glic/gemini_enterprise/geic_pref_names.h"
#include "chrome/browser/glic/glic_pref_names.h"
#include "chrome/browser/glic/host/glic_internals.mojom.h"
#include "chrome/browser/glic/host/glic_internals_page_handler.h"
#include "chrome/browser/glic/host/glic_internals_ui.h"
#include "chrome/browser/glic/host/glic_ui.h"
#include "chrome/browser/glic/host/guest_util.h"
#include "chrome/browser/glic/host/host.h"
#include "chrome/browser/glic/public/features.h"
#include "chrome/browser/glic/public/glic_enabling.h"
#include "chrome/browser/glic/public/glic_feature.h"
#include "chrome/browser/glic/public/glic_fre_store.h"
#include "chrome/browser/glic/public/glic_provider_spec.h"
#include "chrome/browser/glic/public/provider_features.h"
#include "chrome/browser/glic/service/glic_instance_impl.h"
#include "chrome/browser/glic/test_support/glic_browser_test.h"
#include "chrome/browser/glic/test_support/scoped_geic_test_features.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_features.h"
#include "chrome/test/base/chrome_test_utils.h"
#include "chrome/test/base/platform_browser_test.h"
#include "components/actor/core/actor_surface.h"
#include "components/actor/core/actor_surface_handle.h"
#include "components/prefs/pref_change_registrar.h"
#include "components/prefs/pref_service.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_ui.h"
#include "content/public/test/browser_test.h"
#include "content/public/test/browser_test_utils.h"
#include "mojo/public/cpp/bindings/remote.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/url_constants.h"

namespace glic {

namespace {

constexpr char kWaitForInternalsLoaded[] = R"js(
  customElements.whenDefined('glic-internals-app').then(() => true)
)js";

// Loads chrome://glic/internals in `contents`, revokes Glic consent through the
// page handler, and waits until `pref_name` in `prefs` changes.
void RevokeGlicConsentFromInternals(content::WebContents* contents,
                                    PrefService* prefs,
                                    const char* pref_name) {
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  base::RunLoop run_loop;
  PrefChangeRegistrar pref_registrar;
  pref_registrar.Init(prefs);
  pref_registrar.Add(pref_name, run_loop.QuitClosure());

  constexpr char kRevokeGlicConsent[] = R"js(
    (() => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }
      app.browserProxy_.handler.revokeGlicConsent();
      return 'ok';
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kRevokeGlicConsent));
  run_loop.Run();
}

// Loads the Debug Controls tab of chrome://glic/internals in `contents`, and
// waits until the page has received and rendered its data.
[[nodiscard]] bool LoadInternalsDebugTab(content::WebContents* contents) {
  // Whether chrome://glic/internals has received and rendered its data.
  static constexpr char kInternalsDataLoaded[] = R"js(
    !!document.querySelector('glic-internals-app')
        ?.shadowRoot?.getElementById('general.status')
  )js";
  return chrome_test_utils::NavigateToURL(
             contents, GURL("chrome://glic/internals#debug")) &&
         base::test::RunUntil([contents] {
           return content::EvalJs(contents, kInternalsDataLoaded).ExtractBool();
         });
}

// Evaluates `expression` in chrome://glic/internals, with `root` bound to the
// internals app's shadow root.
content::EvalJsResult EvalInInternalsApp(content::WebContents* contents,
                                         std::string_view expression) {
  return content::EvalJs(
      contents, base::StrCat({"(root => ", expression,
                              ")(document.querySelector('glic-internals-app')"
                              ".shadowRoot)"}));
}

// Returns the data that chrome://glic/internals' page handler reports for the
// profile of `contents`.
mojom::InternalsDataPayloadPtr GetInternalsData(
    content::WebContents* contents) {
  mojo::Remote<mojom::InternalsPageHandler> remote;
  GlicInternalsPageHandler handler(contents,
                                   remote.BindNewPipeAndPassReceiver());
  base::test::TestFuture<mojom::InternalsDataPayloadPtr> future;
  remote->GetInternalsDataPayload(future.GetCallback());
  return future.Take();
}

// Returns `option` of the options that Trigger Invoke would send, as a string.
content::EvalJsResult GetInvokeOption(content::WebContents* contents,
                                      std::string_view option) {
  return EvalInInternalsApp(
      contents, content::JsReplace(
                    "String(root.host.buildInvokeOptions_()[$1])", option));
}

// Returns the features that the provider spec of `profile` supports, as the
// page handler should report them.
std::vector<mojom::GlicFeature> GetExpectedSupportedFeatures(Profile* profile) {
  const GlicProviderSpec& spec = GetGlicProviderSpec(profile);
  std::vector<mojom::GlicFeature> features;
  for (GlicFeature feature : base::EnumSet<GlicFeature>::All()) {
    if (spec.SupportsFeature(feature)) {
      features.push_back(feature);
    }
  }
  return features;
}

}  // namespace

class GlicInternalsBrowserTest : public PlatformBrowserTest {
 public:
  GlicInternalsBrowserTest() {
    scoped_feature_list_.InitAndEnableFeature(features::kGlic);
  }

 private:
  base::test::ScopedFeatureList scoped_feature_list_;
};

// Enables GEiC before the profile is created, so that the profile is latched
// to Gemini Enterprise.
class GlicInternalsGeicBrowserTest : public GlicInternalsBrowserTest {
 private:
  ScopedGeicTestFeatures geic_features_;
};

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       RevokeGlicConsentResetsConsumerFreAndLocalState) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  profile->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      std::to_underlying(prefs::FreStatus::kCompleted));
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetInteger(
      prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(prefs::DefaultHotkeyScope::kGlobal));

  RevokeGlicConsentFromInternals(chrome_test_utils::GetActiveWebContents(this),
                                 local_state, prefs::kGlicDefaultHotkeyScope);

  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicCompletedFre),
            std::to_underlying(prefs::FreStatus::kNotStarted));
  EXPECT_EQ(local_state->GetInteger(prefs::kGlicDefaultHotkeyScope),
            std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsGeicBrowserTest,
                       RevokeGlicConsentResetsGeicFre) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  GetGlicProviderSpec(profile).GetFreStore().SetStatus(
      profile, prefs::FreStatus::kCompleted);
  ASSERT_TRUE(GlicEnabling::HasConsentedForProfile(profile));
  // Neither the consumer FRE nor the browser-wide launcher and hotkey prefs
  // should be touched.
  profile->GetPrefs()->SetInteger(
      prefs::kGlicCompletedFre,
      std::to_underlying(prefs::FreStatus::kCompleted));
  PrefService* local_state = g_browser_process->local_state();
  local_state->SetInteger(
      prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(prefs::DefaultHotkeyScope::kGlobal));

  RevokeGlicConsentFromInternals(chrome_test_utils::GetActiveWebContents(this),
                                 profile->GetPrefs(),
                                 geic::prefs::kGeicCompletedFre);

  EXPECT_FALSE(GlicEnabling::HasConsentedForProfile(profile));
  EXPECT_EQ(GlicEnabling::GetCompletedFre(profile),
            prefs::FreStatus::kNotStarted);
  EXPECT_EQ(profile->GetPrefs()->GetInteger(prefs::kGlicCompletedFre),
            std::to_underlying(prefs::FreStatus::kCompleted));
  EXPECT_EQ(local_state->GetInteger(prefs::kGlicDefaultHotkeyScope),
            std::to_underlying(prefs::DefaultHotkeyScope::kGlobal));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest, ReportsGeminiProvider) {
  mojom::InternalsDataPayloadPtr data =
      GetInternalsData(chrome_test_utils::GetActiveWebContents(this));

  EXPECT_EQ(data->provider, mojom::GlicProviderType::kGemini);
  EXPECT_TRUE(data->enablement->gemini_account_eligibility_checked);
  EXPECT_EQ(data->supported_features,
            GetExpectedSupportedFeatures(chrome_test_utils::GetProfile(this)));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsGeicBrowserTest, ReportsGeicProvider) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);

  mojom::InternalsDataPayloadPtr data = GetInternalsData(contents);
  EXPECT_EQ(data->provider, mojom::GlicProviderType::kGeminiEnterprise);
  // Gemini Enterprise skips the Gemini account eligibility checks.
  EXPECT_FALSE(data->enablement->gemini_account_eligibility_checked);
  EXPECT_EQ(data->enablement->actuation_eligibility,
            mojom::ActuationEligibility::kProviderUnsupported);
  EXPECT_EQ(data->enablement->glic_api_actuation_eligibility,
            mojom::ActuationEligibility::kProviderUnsupported);
  EXPECT_EQ(data->supported_features, GetExpectedSupportedFeatures(profile));

  // `fre_is_consented` reads the GEiC FRE.
  EXPECT_FALSE(data->enablement->fre_is_consented);
  GetGlicProviderSpec(profile).GetFreStore().SetStatus(
      profile, prefs::FreStatus::kCompleted);
  EXPECT_TRUE(GetInternalsData(contents)->enablement->fre_is_consented);
}

// Consumer Gemini invokes auto submit by default.
IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest, InvokeAutoSubmitsByDefault) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(LoadInternalsDebugTab(contents));

  EXPECT_EQ("true", GetInvokeOption(contents, "autoSubmit"));
  EXPECT_EQ("true", GetInvokeOption(contents, "showPanel"));
}

// Gemini Enterprise disables the client invoke controls, so invokes don't auto
// submit or send a payload, even though the controls' state says otherwise.
IN_PROC_BROWSER_TEST_F(GlicInternalsGeicBrowserTest,
                       InvokeSendsNoClientInvokeOptions) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(LoadInternalsDebugTab(contents));
  ASSERT_EQ(true, EvalInInternalsApp(contents, "root.host.invokeAutoSubmit_"));
  ASSERT_TRUE(EvalInInternalsApp(
                  contents, content::JsReplace(
                                "root.host.invokeInvocationSource_ = $1",
                                static_cast<int>(
                                    mojom::InvocationSource::kUniversalCart)))
                  .is_ok());

  EXPECT_EQ("false", GetInvokeOption(contents, "autoSubmit"));
  EXPECT_EQ("null", GetInvokeOption(contents, "showPanel"));
  EXPECT_EQ("null", GetInvokeOption(contents, "payload"));
}

// Disables experimental triggering screenshots to verify the debug control is
// ignored when the feature is unsupported.
class GlicInternalsNoScreenshotBrowserTest : public GlicInternalsBrowserTest {
 public:
  GlicInternalsNoScreenshotBrowserTest() {
    screenshot_feature_list_.InitAndDisableFeature(
        features::kGlicExperimentalTriggeringScreenshot);
  }

 private:
  base::test::ScopedFeatureList screenshot_feature_list_;
};

// Without experimental triggering screenshots, Test Take Screenshot is
// disabled, so invokes don't take a screenshot even if its state is on.
IN_PROC_BROWSER_TEST_F(GlicInternalsNoScreenshotBrowserTest,
                       InvokeIgnoresDisabledTakeScreenshot) {
  ASSERT_FALSE(
      GetGlicProviderSpec(chrome_test_utils::GetProfile(this))
          .SupportsFeature(GlicFeature::kExperimentalTriggeringScreenshot));
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(LoadInternalsDebugTab(contents));
  ASSERT_EQ(true, EvalInInternalsApp(contents,
                                     "root.host.invokeTakeScreenshot_ = true"));

  EXPECT_EQ("false", GetInvokeOption(contents, "takeScreenshot"));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       InternalsSubpathInstantiatesGlicInternalsUI) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_TRUE(contents->GetWebUI());
  EXPECT_TRUE(contents->GetWebUI()->GetController()->GetAs<GlicInternalsUI>());
  EXPECT_FALSE(contents->GetWebUI()->GetController()->GetAs<GlicUI>());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       InternalsTrailingSlashSubpathLoadsCorrectly) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals/")));
  ASSERT_TRUE(contents->GetWebUI());
  EXPECT_TRUE(contents->GetWebUI()->GetController()->GetAs<GlicInternalsUI>());
  EXPECT_FALSE(contents->GetWebUI()->GetController()->GetAs<GlicUI>());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest, GuestUrlQueryParams) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);

  mojo::Remote<mojom::InternalsPageHandler> remote;
  GlicInternalsPageHandler handler(contents,
                                   remote.BindNewPipeAndPassReceiver());

  // Initially empty.
  {
    base::test::TestFuture<mojom::InternalsDataPayloadPtr> future;
    remote->GetInternalsDataPayload(future.GetCallback());
    EXPECT_TRUE(future.Take()->config->guest_url_query_params.empty());
  }

  // Set query parameters.
  remote->SetGuestUrlQueryParams("foo=bar&forced_rollout_stage=dogfood");
  {
    base::test::TestFuture<mojom::InternalsDataPayloadPtr> future;
    remote->GetInternalsDataPayload(future.GetCallback());
    auto payload = future.Take();
    EXPECT_EQ(payload->config->guest_url_query_params,
              "foo=bar&forced_rollout_stage=dogfood");
  }

  // Clear all params by setting empty string.
  remote->SetGuestUrlQueryParams("");
  {
    base::test::TestFuture<mojom::InternalsDataPayloadPtr> future;
    remote->GetInternalsDataPayload(future.GetCallback());
    EXPECT_TRUE(future.Take()->config->guest_url_query_params.empty());
  }
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       DiagnosticsMarkdownGeneratesFromDOM) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kCheckDiagnosticsMarkdown[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.data_ &&
            app.shadowRoot.querySelector('#general-contents table')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 100));
      }
      const md = app.getDiagnosticsMarkdown_();
      if (!md.includes('# Glic Internals Diagnostics')) {
        return 'missing-header: ' + md;
      }
      if (!md.includes('## Enablement State') ||
          !md.includes('| Status | Property |')) {
        return 'missing-enablement-table: ' + md;
      }
      if (!md.includes('## Configuration') ||
          !md.includes('| Guest URL |')) {
        return 'missing-config-table: ' + md;
      }

      // Switch to Debug Controls tab and verify markdown still generates
      // identically even when the general tab is hidden.
      app.selectedTabIndex_ = 1;
      await app.updateComplete;
      const mdHidden = app.getDiagnosticsMarkdown_();
      const stripTimestamp = s => s.replace(/- \*\*Timestamp:\*\* [^\n]+\n/, '');
      if (stripTimestamp(md) !== stripTimestamp(mdHidden)) {
        return 'mismatch-when-hidden: ' + mdHidden;
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok", content::EvalJs(contents, kCheckDiagnosticsMarkdown));
}

IN_PROC_BROWSER_TEST_F(
    GlicInternalsBrowserTest,
    DebugControlsEnumDropdownsExcludeBoundsAndSelectCleanly) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kCheckDropdowns[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }

      // Switch to Debug Controls tab and wait for rendering.
      app.selectedTabIndex_ = 1;
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#invokeActuationTargetSelect')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      const selectIds = [
        'invokeInvocationSourceSelect',
        'invokeFreCompletionWaitModeSelect',
        'invokeFeatureModeSelect',
        'invokeActuationTargetSelect',
      ];

      for (const id of selectIds) {
        const select = app.shadowRoot.querySelector(`#${id}`);
        if (!select) {
          return `missing-select-${id}`;
        }
        const optionTexts = Array.from(select.options).map(o => o.text);
        if (optionTexts.includes('MIN_VALUE') ||
            optionTexts.includes('MAX_VALUE')) {
          return `bounds-present-in-${id}: ${JSON.stringify(optionTexts)}`;
        }
      }

      // Test selecting kUnknown (value 0) in Actuation Target.
      const actuationSelect =
          app.shadowRoot.querySelector('#invokeActuationTargetSelect');
      const actuationSelected = actuationSelect.selectedOptions[0].text;
      if (actuationSelected !== 'kAgentDecides') {
        return `unexpected-initial-actuation: ${actuationSelected}`;
      }

      actuationSelect.value = '0';
      actuationSelect.dispatchEvent(new Event('change'));
      await app.updateComplete;

      const actuationUpdated = actuationSelect.selectedOptions[0].text;
      if (actuationUpdated !== 'kUnknown') {
        return `failed-first-click-select-kUnknown: ${actuationUpdated}`;
      }
      if (app.invokeActuationTarget_ !== 0) {
        return `state-mismatch-kUnknown: ${app.invokeActuationTarget_}`;
      }

      // Test selecting kExperimentalTriggering (value 3) in Feature Mode.
      const featureSelect =
          app.shadowRoot.querySelector('#invokeFeatureModeSelect');
      const featureSelected = featureSelect.selectedOptions[0].text;
      if (featureSelected !== 'kUnspecified') {
        return `unexpected-initial-feature: ${featureSelected}`;
      }
      featureSelect.value = '3';
      featureSelect.dispatchEvent(new Event('change'));
      await app.updateComplete;

      const featureUpdated = featureSelect.selectedOptions[0].text;
      if (featureUpdated !== 'kExperimentalTriggering') {
        return 'failed-first-click-select-kExperimentalTriggering: ' +
            featureUpdated;
      }
      if (app.invokeFeatureMode_ !== 3) {
        return `state-mismatch-feature: ${app.invokeFeatureMode_}`;
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok", content::EvalJs(contents, kCheckDropdowns));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       HotkeyGlobalScopeMigratedCheckboxTogglesLocalPref) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);

  // Set initial state to not migrated before loading chrome://glic/internals.
  local_state->SetInteger(
      prefs::kGlicDefaultHotkeyScope,
      std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated));

  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kSwitchToDebugControlsAndVerifyInitial[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }

      // Switch to Debug Controls tab and wait for rendering.
      app.selectedTabIndex_ = 1;
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#hotkeyGlobalScopeMigratedCheckbox')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      const checkbox =
          app.shadowRoot.querySelector('#hotkeyGlobalScopeMigratedCheckbox');
      if (!checkbox) {
        return 'missing-checkbox';
      }

      if (checkbox.checked !== false) {
        return `expected-unchecked-initially-got-${checkbox.checked}`;
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok",
            content::EvalJs(contents, kSwitchToDebugControlsAndVerifyInitial));

  // Toggle checkbox on.
  {
    base::RunLoop run_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicDefaultHotkeyScope, run_loop.QuitClosure());

    constexpr char kClickCheckbox[] = R"js(
      (() => {
        const app = document.querySelector('glic-internals-app');
        const checkbox =
            app.shadowRoot.querySelector('#hotkeyGlobalScopeMigratedCheckbox');
        if (!checkbox) {
          return 'missing-checkbox';
        }
        checkbox.click();
        return 'ok';
      })()
    )js";

    EXPECT_EQ("ok", content::EvalJs(contents, kClickCheckbox));
    run_loop.Run();
    EXPECT_NE(local_state->GetInteger(prefs::kGlicDefaultHotkeyScope),
              std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated));
  }

  // Toggle checkbox off.
  {
    base::RunLoop run_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicDefaultHotkeyScope, run_loop.QuitClosure());

    constexpr char kClickCheckbox[] = R"js(
      (() => {
        const app = document.querySelector('glic-internals-app');
        const checkbox =
            app.shadowRoot.querySelector('#hotkeyGlobalScopeMigratedCheckbox');
        if (!checkbox) {
          return 'missing-checkbox';
        }
        checkbox.click();
        return 'ok';
      })()
    )js";

    EXPECT_EQ("ok", content::EvalJs(contents, kClickCheckbox));
    run_loop.Run();
    EXPECT_EQ(local_state->GetInteger(prefs::kGlicDefaultHotkeyScope),
              std::to_underlying(prefs::DefaultHotkeyScope::kNotMigrated));
  }
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       NavigatingToDebugHashOpensDebugTab) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#debug")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kVerifyDebugTab[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#debug-controls-contents')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 1) {
        return `expected-tab-index-1-got-${app.selectedTabIndex_}`;
      }

      const generalContents =
          app.shadowRoot.querySelector('#general-contents');
      if (!generalContents || !generalContents.hidden) {
        return 'general-contents-should-be-hidden';
      }

      const debugContents =
          app.shadowRoot.querySelector('#debug-controls-contents');
      if (!debugContents || debugContents.hidden) {
        return 'debug-contents-should-not-be-hidden';
      }

      if (window.location.hash !== '#debug') {
        return `expected-hash-#debug-got-${window.location.hash}`;
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok", content::EvalJs(contents, kVerifyDebugTab));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       NavigatingToGeneralHashOpensGeneralTab) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#general")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kVerifyGeneralTab[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#general-contents')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 0) {
        return `expected-tab-index-0-got-${app.selectedTabIndex_}`;
      }

      const generalContents =
          app.shadowRoot.querySelector('#general-contents');
      if (!generalContents || generalContents.hidden) {
        return 'general-contents-should-not-be-hidden';
      }

      const debugContents =
          app.shadowRoot.querySelector('#debug-controls-contents');
      if (!debugContents || !debugContents.hidden) {
        return 'debug-contents-should-be-hidden';
      }

      if (window.location.hash !== '#general') {
        return `expected-hash-#general-got-${window.location.hash}`;
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok", content::EvalJs(contents, kVerifyGeneralTab));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       TabSwitchingUpdatesUrlHashAndHashchangeUpdatesTab) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals")));
  ASSERT_TRUE(contents->GetWebUI());

  EXPECT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kTestTabSwitching[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }
      let tabs = null;
      let tabElements = [];
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        tabs = app.shadowRoot ? app.shadowRoot.querySelector('#tabs') : null;
        if (tabs && tabs.shadowRoot) {
          await tabs.updateComplete;
          tabElements = tabs.shadowRoot.querySelectorAll('.tab');
          if (tabElements.length >= 2) {
            break;
          }
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (!tabs || !tabs.shadowRoot) {
        return 'missing-cr-tabs';
      }
      if (tabElements.length < 2) {
        return `expected-at-least-2-tabs-got-${tabElements.length}`;
      }

      // Verify initially on general tab.
      if (app.selectedTabIndex_ !== 0) {
        return `expected-initial-tab-0-got-${app.selectedTabIndex_}`;
      }

      // 1. Click Debug Controls tab button.
      tabElements[1].click();
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        const gen = app.shadowRoot ? app.shadowRoot.querySelector('#general-contents') : null;
        const dbg = app.shadowRoot ? app.shadowRoot.querySelector('#debug-controls-contents') : null;
        if (app.selectedTabIndex_ === 1 && window.location.hash === '#debug' &&
            gen && gen.hidden === true && dbg && dbg.hidden === false) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 1) {
        return `expected-tab-1-after-click-got-${app.selectedTabIndex_}`;
      }
      if (window.location.hash !== '#debug') {
        return `expected-hash-#debug-after-click-got-${window.location.hash}`;
      }
      if (app.shadowRoot.querySelector('#general-contents').hidden !== true) {
        return 'general-contents-should-be-hidden-after-switch-to-debug';
      }
      if (app.shadowRoot.querySelector('#debug-controls-contents').hidden !== false) {
        return 'debug-contents-should-be-visible-after-switch-to-debug';
      }

      // 2. Click General tab button.
      const freshTabs = tabs.shadowRoot.querySelectorAll('.tab');
      freshTabs[0].click();
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        const gen = app.shadowRoot ? app.shadowRoot.querySelector('#general-contents') : null;
        const dbg = app.shadowRoot ? app.shadowRoot.querySelector('#debug-controls-contents') : null;
        if (app.selectedTabIndex_ === 0 && window.location.hash === '#general' &&
            gen && gen.hidden === false && dbg && dbg.hidden === true) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 0) {
        return `expected-tab-0-after-click-got-${app.selectedTabIndex_}`;
      }
      if (window.location.hash !== '#general') {
        return `expected-hash-#general-after-click-got-${window.location.hash}`;
      }
      if (app.shadowRoot.querySelector('#general-contents').hidden !== false) {
        return 'general-contents-should-be-visible-after-switch-to-general';
      }
      if (app.shadowRoot.querySelector('#debug-controls-contents').hidden !== true) {
        return 'debug-contents-should-be-hidden-after-switch-to-general';
      }

      // 3. Navigate via location.hash change to #debug.
      window.location.hash = '#debug';
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        const gen = app.shadowRoot ? app.shadowRoot.querySelector('#general-contents') : null;
        const dbg = app.shadowRoot ? app.shadowRoot.querySelector('#debug-controls-contents') : null;
        if (app.selectedTabIndex_ === 1 && window.location.hash === '#debug' &&
            gen && gen.hidden === true && dbg && dbg.hidden === false) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 1) {
        return `expected-tab-1-after-hashchange-got-${app.selectedTabIndex_}`;
      }
      if (window.location.hash !== '#debug') {
        return `expected-hash-#debug-after-hashchange-got-${window.location.hash}`;
      }
      if (app.shadowRoot.querySelector('#general-contents').hidden !== true) {
        return 'general-contents-should-be-hidden-after-hashchange-to-debug';
      }
      if (app.shadowRoot.querySelector('#debug-controls-contents').hidden !== false) {
        return 'debug-contents-should-be-visible-after-hashchange-to-debug';
      }

      // 4. Navigate via location.hash change to #general.
      window.location.hash = '#general';
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        const gen = app.shadowRoot ? app.shadowRoot.querySelector('#general-contents') : null;
        const dbg = app.shadowRoot ? app.shadowRoot.querySelector('#debug-controls-contents') : null;
        if (app.selectedTabIndex_ === 0 && window.location.hash === '#general' &&
            gen && gen.hidden === false && dbg && dbg.hidden === true) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }

      if (app.selectedTabIndex_ !== 0) {
        return `expected-tab-0-after-hashchange-got-${app.selectedTabIndex_}`;
      }
      if (window.location.hash !== '#general') {
        return `expected-hash-#general-after-hashchange-got-${window.location.hash}`;
      }
      if (app.shadowRoot.querySelector('#general-contents').hidden !== false) {
        return 'general-contents-should-be-visible-after-hashchange-to-general';
      }
      if (app.shadowRoot.querySelector('#debug-controls-contents').hidden !== true) {
        return 'debug-contents-should-be-hidden-after-hashchange-to-general';
      }

      return 'ok';
    })()
  )js";

  EXPECT_EQ("ok", content::EvalJs(contents, kTestTabSwitching));
}

// Uses the glic test client, which logs every invoke() call it receives in
// #invocationLog.
class GlicInternalsInvokeBrowserTest
    : public GlicBrowserTestMixin<PlatformBrowserTest> {
 public:
  GlicInternalsInvokeBrowserTest() {
    SetGlicPagePath("/glic/test_client/index.html");
  }
};

// Verifies that the Use Headless Page checkbox shows only for kTargetSurface
// and is disabled while Auto Submit is off, and that Trigger Invoke with it
// checked creates a headless surface and sends its ID to the client as
// actuationTabId. Navigating away from the internals page destroys the
// surface.
IN_PROC_BROWSER_TEST_F(GlicInternalsInvokeBrowserTest,
                       HeadlessActuationSendsHeadlessSurfaceId) {
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(LoadInternalsDebugTab(contents));

  constexpr char kTriggerHeadlessInvoke[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      if (!app) {
        return 'app-missing';
      }

      const select =
          app.shadowRoot.querySelector('#invokeActuationTargetSelect');
      if (!select) {
        return 'missing-select';
      }
      if (app.shadowRoot.querySelector('#invokeHeadlessActuationCheckbox')) {
        return 'checkbox-shown-before-target-surface';
      }

      const targetSurfaceOption = Array.from(select.options).find(
          option => option.textContent.trim() === 'kTargetSurface');
      if (!targetSurfaceOption) {
        return 'missing-target-surface-option';
      }
      select.value = targetSurfaceOption.value;
      select.dispatchEvent(new Event('change'));
      await app.updateComplete;
      const checkbox =
          app.shadowRoot.querySelector('#invokeHeadlessActuationCheckbox');
      if (!checkbox) {
        return 'missing-checkbox';
      }
      if (checkbox.disabled) {
        return 'checkbox-disabled-with-auto-submit';
      }

      app.invokeAutoSubmit_ = false;
      await app.updateComplete;
      if (!checkbox.disabled) {
        return 'checkbox-not-disabled-without-auto-submit';
      }

      app.invokeAutoSubmit_ = true;
      await app.updateComplete;
      if (checkbox.disabled) {
        return 'checkbox-still-disabled-after-auto-submit-restored';
      }

      checkbox.click();
      await app.updateComplete;
      if (!app.invokeHeadlessActuation_) {
        return 'checkbox-did-not-update-state';
      }

      // onTriggerInvokeClick_() resolves after it logs the invoke result.
      await app.onTriggerInvokeClick_();
      const result = app.invokeLogs_.at(-1);
      return result.includes('SUCCESS') ? 'ok' : `invoke-failed: ${result}`;
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kTriggerHeadlessInvoke));

  tabs::TabInterface* tab = tabs::TabInterface::MaybeGetFromContents(contents);
  ASSERT_TRUE(tab);
  GlicInstanceImpl* instance = GetInstanceForTab(tab);
  ASSERT_TRUE(instance);
  content::RenderFrameHost* guest_frame = instance->host().GetGuestMainFrame();
  ASSERT_TRUE(guest_frame);

  constexpr char kGetActuationTabId[] = R"js(
    (() => {
      const log = document.getElementById('invocationLog').textContent;
      const match = log.match(/"actuationTabId": "(-?\d+)"/);
      return match ? Number(match[1]) : 0;
    })()
  )js";
  const int actuation_tab_id =
      content::EvalJs(guest_frame, kGetActuationTabId).ExtractInt();
  ASSERT_NE(actuation_tab_id, 0);

  // The ID must resolve to a headless surface of this profile.
  actor::ActorKeyedService* actor_service =
      actor::ActorKeyedService::Get(GetProfile());
  ASSERT_TRUE(actor_service);
  actor::ActorSurface* surface = actor_service->GetSurfaceRegistry().Get(
      actor::ActorSurfaceHandle::FromRawValue(actuation_tab_id));
  ASSERT_TRUE(surface);
  EXPECT_FALSE(surface->IsTab());

  // GlicInternalsPageHandler owns the headless surface, so navigating away
  // from chrome://glic/internals destroys the surface.
  const actor::ActorSurfaceHandle handle = surface->GetHandle();
  ASSERT_TRUE(
      chrome_test_utils::NavigateToURL(contents, GURL(url::kAboutBlankURL)));
  EXPECT_TRUE(base::test::RunUntil(
      [&] { return !actor_service->GetSurfaceRegistry().Get(handle); }));
}

IN_PROC_BROWSER_TEST_F(GlicInternalsBrowserTest,
                       UiLanguageSelectorUpdatesPrefGuestUrlAndDiagnostics) {
  Profile* profile = chrome_test_utils::GetProfile(this);
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);
  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);

  // Deep-link directly to #debug.language.
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#debug.language")));
  ASSERT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  // Verify label text, locale options, live filtering, and option click via
  // real DOM events.
  {
    base::RunLoop pref_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicUiLocaleOverride, pref_loop.QuitClosure());

    constexpr char kFilterAndSelectPreset[] = R"js(
      (async () => {
        const app = document.querySelector('glic-internals-app');
        if (!app) {
          return 'app-missing';
        }
        for (let i = 0; i < 50; ++i) {
          await app.updateComplete;
          if (app.data_?.config?.availableUiLocales?.length > 2 &&
              app.shadowRoot.querySelector('#uiLocaleInput')) {
            break;
          }
          await new Promise(resolve => setTimeout(resolve, 50));
        }
        if (app.selectedTabIndex_ !== 1) {
          return `expected-debug-tab-got-${app.selectedTabIndex_}`;
        }
        const label =
            app.shadowRoot.querySelector('label[id="debug.language"]');
        const labelText =
            label ? label.textContent.replace(/\s+/g, ' ').trim() : '';
        if (labelText !== 'Glic UI Language (hl)') {
          return `unexpected-label-text: ${labelText}`;
        }
        if (app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
          return 'unexpected-reload-banner-before-change';
        }

        const input = app.shadowRoot.querySelector('#uiLocaleInput');
        input.focus();
        input.dispatchEvent(new FocusEvent('focus'));
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#uiLocaleListbox')) {
          return 'unexpected-listbox-on-bare-focus';
        }

        input.click();
        await app.updateComplete;

        const listbox = app.shadowRoot.querySelector('#uiLocaleListbox');
        if (!listbox) {
          return 'missing-listbox-on-click';
        }
        const codes = Array.from(
            listbox.querySelectorAll('.ui-locale-option'),
            el => el.dataset.code);
        if (!codes.includes('') || !codes.includes('hi')) {
          return `missing-expected-locales: ${JSON.stringify(codes)}`;
        }

        // Filter by typing part of the language name.
        input.value = 'Hindi';
        input.dispatchEvent(new Event('input', {bubbles: true}));
        await app.updateComplete;

        const hiOption = app.shadowRoot.querySelector(
            '.ui-locale-option[data-code="hi"]');
        if (!hiOption) {
          return 'missing-filtered-hi-option';
        }
        hiOption.dispatchEvent(new MouseEvent('mousedown', {bubbles: true}));
        hiOption.click();
        return 'ok';
      })()
    )js";
    ASSERT_EQ("ok", content::EvalJs(contents, kFilterAndSelectPreset));
    pref_loop.Run();
  }

  EXPECT_EQ("hi", local_state->GetString(prefs::kGlicUiLocaleOverride));
  EXPECT_THAT(glic::GetGuestURL(profile).spec(), testing::HasSubstr("hl=hi"));

  constexpr char kVerifyPostSelectUi[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.data_?.config?.guestUrl?.includes('hl=hi') &&
            app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      if (!app.data_.config.guestUrl.includes('hl=hi')) {
        return `unexpected-guest-url: ${app.data_.config.guestUrl}`;
      }
      if (!app.shadowRoot.querySelector('#resetUiLocaleButton')) {
        return 'missing-reset-button';
      }
      if (!app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
        return 'missing-reload-banner';
      }
      const md = app.getDiagnosticsMarkdown_();
      if (!md.includes('| UI Language Override | hi |')) {
        return `missing-diagnostics-row: ${md}`;
      }
      const dismissBtn =
          app.shadowRoot.querySelector('#dismissUiLocaleReloadButton');
      if (!dismissBtn) {
        return 'missing-dismiss-button';
      }
      // Simulate refocusing the tab when `#uiLocaleInput` was previously
      // focused (e.g. clicking `X` while the Glic side panel had focus); this
      // must not reopen `#uiLocaleListbox` over `#dismissUiLocaleReloadButton`.
      const input = app.shadowRoot.querySelector('#uiLocaleInput');
      input.dispatchEvent(new FocusEvent('focus'));
      await app.updateComplete;
      if (app.shadowRoot.querySelector('#uiLocaleListbox')) {
        return 'listbox-reopened-on-tab-refocus';
      }
      dismissBtn.click();
      await app.updateComplete;
      if (app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
        return 'reload-banner-not-dismissed';
      }
      return 'ok';
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kVerifyPostSelectUi));
  EXPECT_EQ("hi", local_state->GetString(prefs::kGlicUiLocaleOverride));

  // Verify loading a fresh chrome://glic/internals page restores the persisted
  // preset in `#uiLocaleInput` without showing the banner.
  ASSERT_TRUE(
      chrome_test_utils::NavigateToURL(contents, GURL(url::kAboutBlankURL)));
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#debug.language")));
  ASSERT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));
  constexpr char kVerifyPersistedPresetOnLoad[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        const input = app.shadowRoot.querySelector('#uiLocaleInput');
        if (input && input.value) {
          if (app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
            return 'unexpected-banner-after-reload';
          }
          return input.value;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      return 'timed-out';
    })()
  )js";
  ASSERT_EQ("Hindi (hi)",
            content::EvalJs(contents, kVerifyPersistedPresetOnLoad));

  // Reject malformed URL on Enter keydown, verify Refresh clears the error, and
  // accept canonicalized BCP-47 ("es_MX" -> "es-MX") via Enter keydown.
  constexpr char kTestInvalidAndRefreshClearsError[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      const input = app.shadowRoot.querySelector('#uiLocaleInput');
      input.value = 'https://gemini.google.com/glic?hl=ja';
      input.dispatchEvent(new Event('input', {bubbles: true}));
      await app.updateComplete;
      input.dispatchEvent(
          new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));

      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#uiLocaleErrorMsg')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      if (!app.shadowRoot.querySelector('#uiLocaleErrorMsg')) {
        return 'expected-error-msg-for-url';
      }

      const refreshBtn = app.shadowRoot.querySelector('#refreshButton');
      refreshBtn.click();
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (!app.shadowRoot.querySelector('#uiLocaleErrorMsg') &&
            input.value === 'Hindi (hi)') {
          return 'ok';
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      return `refresh-did-not-clear-error: value=${input.value}`;
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kTestInvalidAndRefreshClearsError));

  {
    base::RunLoop pref_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicUiLocaleOverride, pref_loop.QuitClosure());

    // Typing an exact locale code (`de`) pre-selects `German (de)` rather than
    // an earlier substring match (`Default (Chrome UI language: ...)`).
    constexpr char kApplyExactCodeDeViaEnter[] = R"js(
      (async () => {
        const app = document.querySelector('glic-internals-app');
        const input = app.shadowRoot.querySelector('#uiLocaleInput');
        input.value = 'de';
        input.dispatchEvent(new Event('input', {bubbles: true}));
        await app.updateComplete;
        input.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
        return 'ok';
      })()
    )js";
    ASSERT_EQ("ok", content::EvalJs(contents, kApplyExactCodeDeViaEnter));
    pref_loop.Run();
  }
  EXPECT_EQ("de", local_state->GetString(prefs::kGlicUiLocaleOverride));

  {
    base::RunLoop pref_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicUiLocaleOverride, pref_loop.QuitClosure());

    // Typing `hi` + Enter pre-selects `Hindi (hi)` rather than `Chinese (...)`.
    constexpr char kApplyExactCodeHiViaEnter[] = R"js(
      (async () => {
        const app = document.querySelector('glic-internals-app');
        const input = app.shadowRoot.querySelector('#uiLocaleInput');
        input.value = 'hi';
        input.dispatchEvent(new Event('input', {bubbles: true}));
        await app.updateComplete;
        input.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
        return 'ok';
      })()
    )js";
    ASSERT_EQ("ok", content::EvalJs(contents, kApplyExactCodeHiViaEnter));
    pref_loop.Run();
  }
  EXPECT_EQ("hi", local_state->GetString(prefs::kGlicUiLocaleOverride));

  {
    base::RunLoop pref_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicUiLocaleOverride, pref_loop.QuitClosure());

    // Blurring and reopening `#uiLocaleInput` with unapplied text (`es_MX`)
    // preserves the filtered custom option on Enter ("es_MX" -> "es-MX").
    constexpr char kApplyCustomAfterBlurReopenViaEnter[] = R"js(
      (async () => {
        const app = document.querySelector('glic-internals-app');
        const input = app.shadowRoot.querySelector('#uiLocaleInput');
        input.value = 'es_MX';
        input.dispatchEvent(new Event('input', {bubbles: true}));
        await app.updateComplete;
        input.dispatchEvent(new FocusEvent('blur'));
        await app.updateComplete;
        input.click();
        await app.updateComplete;
        input.dispatchEvent(
            new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
        return 'ok';
      })()
    )js";
    ASSERT_EQ("ok",
              content::EvalJs(contents, kApplyCustomAfterBlurReopenViaEnter));
    pref_loop.Run();
  }
  EXPECT_EQ("es-MX", local_state->GetString(prefs::kGlicUiLocaleOverride));
  EXPECT_THAT(glic::GetGuestURL(profile).spec(),
              testing::HasSubstr("hl=es-MX"));

  // Reopening the dropdown while a custom locale (`es-MX`) is saved keeps
  // `es-MX` in the list and pre-selected so pressing Enter does not clear it.
  constexpr char kReopenSavedCustomAndPressEnter[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.data_?.config?.uiLocaleOverride === 'es-MX') {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      const input = app.shadowRoot.querySelector('#uiLocaleInput');
      input.click();
      await app.updateComplete;
      const activeOpt =
          app.shadowRoot.querySelector('.ui-locale-option.active');
      if (!activeOpt || activeOpt.dataset.code !== 'es-MX') {
        return `unexpected-active-opt: ${activeOpt?.dataset.code}`;
      }
      input.dispatchEvent(
          new KeyboardEvent('keydown', {key: 'Enter', bubbles: true}));
      await app.updateComplete;
      return 'ok';
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kReopenSavedCustomAndPressEnter));
  EXPECT_EQ("es-MX", local_state->GetString(prefs::kGlicUiLocaleOverride));

  // Verify clicking Reset to Default clears the override via real click().
  {
    base::RunLoop pref_loop;
    PrefChangeRegistrar pref_registrar;
    pref_registrar.Init(local_state);
    pref_registrar.Add(prefs::kGlicUiLocaleOverride, pref_loop.QuitClosure());

    constexpr char kClickReset[] = R"js(
      (() => {
        const app = document.querySelector('glic-internals-app');
        const resetBtn = app.shadowRoot.querySelector('#resetUiLocaleButton');
        if (!resetBtn) {
          return 'missing-reset-button';
        }
        resetBtn.click();
        return 'ok';
      })()
    )js";
    ASSERT_EQ("ok", content::EvalJs(contents, kClickReset));
    pref_loop.Run();
  }
  EXPECT_EQ("", local_state->GetString(prefs::kGlicUiLocaleOverride));

  constexpr char kVerifyAfterReset[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (!app.shadowRoot.querySelector('#resetUiLocaleButton')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      if (app.shadowRoot.querySelector('#resetUiLocaleButton')) {
        return 'reset-button-still-present';
      }
      const md = app.getDiagnosticsMarkdown_();
      const expectedRow =
          '| UI Language Override | None (Chrome UI language) |';
      if (!md.includes(expectedRow)) {
        return `unexpected-diagnostics-after-reset: ${md}`;
      }
      return 'ok';
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kVerifyAfterReset));
}

class GlicInternalsExplicitGuestUrlHlBrowserTest
    : public GlicInternalsBrowserTest {
 public:
  GlicInternalsExplicitGuestUrlHlBrowserTest() {
    url_feature_list_.InitWithFeaturesAndParameters(
        {{features::kGlicURLConfig,
          {{features::kGlicGuestURL.name,
            "https://www.example.com/glic?hl=es"}}}},
        {});
  }

 private:
  base::test::ScopedFeatureList url_feature_list_;
};

IN_PROC_BROWSER_TEST_F(GlicInternalsExplicitGuestUrlHlBrowserTest,
                       UiLanguageSelectorWarnsWhenGuestUrlHasExplicitHl) {
  PrefService* local_state = g_browser_process->local_state();
  ASSERT_TRUE(local_state);
  ASSERT_EQ("", local_state->GetString(prefs::kGlicUiLocaleOverride));

  content::WebContents* contents =
      chrome_test_utils::GetActiveWebContents(this);
  ASSERT_TRUE(contents);
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#debug.language")));
  ASSERT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  // Even with no UI language override set, the warning is shown immediately
  // whenever the base guest URL already carries an explicit `hl` parameter.
  constexpr char kVerifyAlwaysShownWarning[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#uiLocaleIgnoredBanner')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      const banner = app.shadowRoot.querySelector('#uiLocaleIgnoredBanner');
      if (!banner || !banner.textContent.includes('hl=es')) {
        return `missing-or-wrong-ignored-banner: ${banner?.textContent}`;
      }
      return 'ok';
    })()
  )js";
  ASSERT_EQ("ok", content::EvalJs(contents, kVerifyAlwaysShownWarning));

  local_state->SetString(prefs::kGlicUiLocaleOverride, "hi");
  ASSERT_TRUE(
      chrome_test_utils::NavigateToURL(contents, GURL(url::kAboutBlankURL)));
  ASSERT_TRUE(chrome_test_utils::NavigateToURL(
      contents, GURL("chrome://glic/internals#debug.language")));
  ASSERT_EQ(true, content::EvalJs(contents, kWaitForInternalsLoaded));

  constexpr char kVerifyIgnoredWarning[] = R"js(
    (async () => {
      const app = document.querySelector('glic-internals-app');
      for (let i = 0; i < 50; ++i) {
        await app.updateComplete;
        if (app.shadowRoot.querySelector('#uiLocaleIgnoredBanner')) {
          break;
        }
        await new Promise(resolve => setTimeout(resolve, 50));
      }
      const banner = app.shadowRoot.querySelector('#uiLocaleIgnoredBanner');
      if (!banner || !banner.textContent.includes('hl=es')) {
        return `missing-or-wrong-ignored-banner: ${banner?.textContent}`;
      }
      if (app.shadowRoot.querySelector('#uiLocaleReloadBanner')) {
        return 'reload-banner-should-be-suppressed';
      }
      const md = app.getDiagnosticsMarkdown_();
      const expectedRow =
          '| UI Language Override | hi (ignored; Guest URL sets hl=es) |';
      if (!md.includes(expectedRow)) {
        return `missing-ignored-diagnostics-row: ${md}`;
      }
      return 'ok';
    })()
  )js";
  EXPECT_EQ("ok", content::EvalJs(contents, kVerifyIgnoredWarning));
}

}  // namespace glic
