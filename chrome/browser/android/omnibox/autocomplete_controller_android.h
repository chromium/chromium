// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_ANDROID_OMNIBOX_AUTOCOMPLETE_CONTROLLER_ANDROID_H_
#define CHROME_BROWSER_ANDROID_OMNIBOX_AUTOCOMPLETE_CONTROLLER_ANDROID_H_

#include <memory>
#include <string>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "chrome/browser/android/omnibox/composebox_query_controller_bridge.h"
#include "chrome/browser/profiles/profile_keyed_service_factory.h"
#include "chrome/browser/ui/android/omnibox/jni_headers/AutocompleteController_shared_jni.h"
#include "components/keyed_service/core/keyed_service.h"
#include "components/omnibox/browser/autocomplete_controller.h"
#include "components/omnibox/browser/autocomplete_input.h"
#include "components/omnibox/browser/omnibox.mojom-shared.h"
#include "components/omnibox/common/input_state.h"
#include "content/public/browser/browser_context.h"
#include "third_party/jni_zero/jni_zero.h"
#include "url/gurl.h"

namespace content {
class NavigationHandle;
}  // namespace content

class AutocompleteResult;
class ChromeAutocompleteProviderClient;
class Profile;


// The native part of the Java AutocompleteController class.
class AutocompleteControllerAndroid : public AutocompleteController::Observer,
                                      public KeyedService {
 public:
  AutocompleteControllerAndroid(
      Profile* profile,
      bool is_low_memory_device);

  AutocompleteControllerAndroid(const AutocompleteControllerAndroid&) = delete;
  AutocompleteControllerAndroid& operator=(
      const AutocompleteControllerAndroid&) = delete;
  ~AutocompleteControllerAndroid() override;

  // Methods that forward to AutocompleteController:
  void Start(
      content::WebContents* web_contents,
      const std::u16string& text,
      int32_t cursor_pos,
      const std::string& desired_tld,
      const GURL& current_url,
      ::metrics::OmniboxEventProto::PageClassification page_classification,
      omnibox::ToolKey tool_mode,
      bool prevent_inline_autocomplete,
      bool in_keyword_mode,
      bool allow_exact_keyword_match,
      bool want_asynchronous_matches);
  void StartPrefetch(
      content::WebContents* web_contents,
      const GURL& current_url,
      ::metrics::OmniboxEventProto::PageClassification page_classification);
  jni_zero::ScopedJavaLocalRef<JAutocompleteMatch> Classify(
      JNIEnv* env,
      const std::u16string& text);
  void OnOmniboxFocused(
      content::WebContents* web_contents,
      const std::u16string& omnibox_text,
      const GURL& current_url,
      ::metrics::OmniboxEventProto::PageClassification page_classification,
      omnibox::ToolKey tool_mode,
      const std::u16string& current_title);
  void Stop(AutocompleteStopReason reason);
  void ResetSession();
  void StartPrewarm(content::WebContents* web_contents);

  void OnSuggestionSelected(
      content::WebContents* web_contents,
      uintptr_t match_ptr,
      int suggestion_line,
      const int32_t j_window_open_disposition,
      const GURL& current_url,
      ::metrics::OmniboxEventProto::PageClassification page_classification,
      int64_t elapsed_time_since_first_modified,
      int32_t completed_length,
      int64_t omnibox_action_ptr);
  // Starts a navigation-likely prefetch for the match at `match_ptr`, which is
  // about to be opened as signaled by `navigation_predictor`.
  bool OnNavigationLikely(
      content::WebContents* web_contents,
      uintptr_t match_ptr,
      int match_index,
      omnibox::mojom::NavigationPredictor navigation_predictor);
  void DeleteMatch(uintptr_t match_ptr);
  void DeleteMatchElement(uintptr_t match_ptr, int32_t element_index);
  GURL UpdateMatchDestinationURLWithAdditionalSearchboxStats(
      uintptr_t match_ptr,
      int64_t elapsed_time_since_input_change);

  // KeyedService:
  void Shutdown() override;

  static void EnsureFactoryBuilt();

  // Pass an instance of the ComposeboxQueryControllerBridge to improve Suggest.
  void SetComposeboxQueryControllerBridge(
      ComposeboxQueryControllerBridge* composebox_controller_bridge);

  // Pass detected voice matches down to VoiceSuggestionsProvider.
  void SetVoiceMatches(const std::vector<std::u16string>& voice_matches,
                       const std::vector<float>& confidence_scores);

  // Pass the information about the suggestion dropdown height changes to the
  // Grouping framework.
  void OnSuggestionDropdownHeightChanged(
      int32_t dropdown_height_with_keyboard_active_px,
      int32_t suggestion_height_px);

  void CreateNavigationObserver(content::NavigationHandle* navigation_handle,
                                uintptr_t match_ptr);

  // Extracts a valid keyword from the provided text and returns the
  // corresponding TemplateURL. This handles text splitting (extracting the
  // first word) and checks if it matches a valid, active keyword.
  // Returns nullptr if no valid keyword is found.
  jni_zero::ScopedJavaLocalRef<JTemplateUrl> GetTemplateUrlForText(
      const std::u16string& text);

  jni_zero::ScopedJavaLocalRef<JAutocompleteController> GetJavaObject() const;

  template <typename T>
  T* SetAutocompleteControllerForTesting(
      std::unique_ptr<T> autocomplete_controller) {
    T* result = autocomplete_controller.get();
    autocomplete_controller_ = std::move(autocomplete_controller);
    return result;
  }

  AutocompleteController* autocomplete_controller_for_test() {
    return autocomplete_controller_.get();
  }

  class Factory : public ProfileKeyedServiceFactory {
   public:
    static AutocompleteControllerAndroid* GetForProfile(Profile* profile);
    static Factory* GetInstance();

   private:
    friend base::NoDestructor<Factory>;

    Factory();
    ~Factory() override;

    // BrowserContextKeyedServiceFactory
    std::unique_ptr<KeyedService> BuildServiceInstanceForBrowserContext(
        content::BrowserContext* profile) const override;
  };

  // Returns WebContents associated with the most recent Autocomplete request.
  content::WebContents* GetContextualTasksWebContents() const;

 private:
  // AutocompleteController::Observer implementation.
  void OnResultChanged(AutocompleteController* controller,
                       bool default_match_changed) override;

  // Notifies the Java AutocompleteController that suggestions were received
  // based on the text the user typed in last.
  void NotifySuggestionsReceived(const AutocompleteResult& autocomplete_result);

  // Prepare renderer process. Called in zero-prefix context.
  // This call may get triggered multiple time during User interaction with the
  // Omnibox - these requests are deduplicated down the call chain.
  void WarmUpRenderProcess() const;

  // Whether the current device is a low-memory device.
  const bool is_low_memory_device_{};

  // Last input we sent to the autocomplete controller.
  AutocompleteInput input_{};

  // Whether we're currently inside a call to Start() that's called
  // from Classify().
  bool inside_synchronous_start_{false};

  // The Profile associated with this instance of AutocompleteControllerAndroid.
  // There should be only one instance of AutocompleteControllerAndroid per
  // Profile. This is orchestrated by AutocompleteControllerFactory java class.
  // Guaranteed to be non-null.
  const raw_ptr<Profile> profile_;

  // Direct reference to AutocompleteController java class. Kept for as long as
  // this instance of AutocompleteControllerAndroid lives: until corresponding
  // Profile gets destroyed.
  // Destruction of Profile triggers destruction of both
  // C++ AutocompleteControllerAndroid and Java AutocompleteController objects.
  // Guaranteed to be non-null.
  const jni_zero::ScopedJavaGlobalRef<JAutocompleteController> java_controller_;

  // AutocompleteController associated with this client. As this is directly
  // associated with the |provider_client_| and indirectly with |profile_|
  // there is exactly one instance per class.
  // Retained throughout the lifetime of the AutocompleteControllerAndroid.
  // Invalidated only immediately before the AutocompleteControllerAndroid is
  // destroyed.
  std::unique_ptr<AutocompleteController> autocomplete_controller_;

  // The ComposeboxQueryController instance related to the same input session.
  // This may and often will be unset.
  base::WeakPtr<ComposeboxQueryControllerBridge>
      composebox_query_controller_bridge_;

  // WebContents associated with the most recent request.
  base::WeakPtr<content::WebContents> contextual_tasks_web_contents_;

  // Number of matches that fit in the visible section of the screen while the
  // software keyboard is active (including the default match).
  size_t num_visible_matches_{6};

  // Factory used to create asynchronously invoked callbacks.
  // Retained throughout the lifetime of the AutocompleteControllerAndroid.
  base::WeakPtrFactory<AutocompleteControllerAndroid> weak_ptr_factory_{this};
};

#endif  // CHROME_BROWSER_ANDROID_OMNIBOX_AUTOCOMPLETE_CONTROLLER_ANDROID_H_
