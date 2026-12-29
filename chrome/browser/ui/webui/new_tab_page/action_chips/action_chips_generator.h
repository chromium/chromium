// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_GENERATOR_H_
#define CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_GENERATOR_H_

#include <optional>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom-forward.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/remote_suggestions_service_simple.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/tab_id_generator.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "services/network/public/cpp/simple_url_loader.h"
#include "third_party/omnibox_proto/page_vertical.pb.h"

namespace content {
class WebContents;
}  // namespace content

// An interface for the class responsible for generating the action chips given
// a tab.
class ActionChipsGenerator {
 public:
  virtual ~ActionChipsGenerator() = default;

  virtual void GenerateActionChips(
      base::optional_ref<const tabs::TabInterface> tab,
      base::OnceCallback<void(std::vector<action_chips::mojom::ActionChipPtr>)>
          callback) = 0;
};

// An implementation of the interface above.
class ActionChipsGeneratorImpl : public ActionChipsGenerator {
 public:
  // ctor for production. `web_contents` may be null (bypassing the prefetch
  // coordinator); if non-null, it must outlive this ActionChipsGeneratorImpl.
  ActionChipsGeneratorImpl(Profile* profile,
                           content::WebContents* web_contents);
  // ctor for testing. `web_contents` may be null (bypassing the prefetch
  // coordinator); if non-null, it must outlive this ActionChipsGeneratorImpl.
  explicit ActionChipsGeneratorImpl(
      const TabIdGenerator* tab_id_generator,
      const AimEligibilityService* aim_eligibility_service,
      std::unique_ptr<AutocompleteProviderClient> client,
      std::unique_ptr<action_chips::RemoteSuggestionsServiceSimple>
          remote_suggestions_service_simple,
      content::WebContents* web_contents = nullptr);
  ~ActionChipsGeneratorImpl() override;

  // Not copyable nor movable.
  ActionChipsGeneratorImpl(const ActionChipsGeneratorImpl&) = delete;
  ActionChipsGeneratorImpl& operator=(const ActionChipsGeneratorImpl&) = delete;

  void GenerateActionChips(
      base::optional_ref<const tabs::TabInterface> tab,
      base::OnceCallback<void(std::vector<action_chips::mojom::ActionChipPtr>)>
          callback) override;

 private:
  struct PendingPrefetchRequest {
    PendingPrefetchRequest(
        action_chips::mojom::TabInfoPtr tab_info,
        base::OnceCallback<
            void(std::vector<action_chips::mojom::ActionChipPtr>)> callback);
    PendingPrefetchRequest(PendingPrefetchRequest&&) noexcept;
    PendingPrefetchRequest& operator=(PendingPrefetchRequest&&) noexcept;
    ~PendingPrefetchRequest();

    action_chips::mojom::TabInfoPtr tab_info;
    base::OnceCallback<void(std::vector<action_chips::mojom::ActionChipPtr>)>
        callback;
  };

  // Synchronously converts parsed suggest results (from either the direct
  // remote request or the NTP ZPS prefetch) into action chips, falling back to
  // steady-state chips when `suggestions` is empty or yields no valid chips.
  std::vector<action_chips::mojom::ActionChipPtr>
  ConvertSuggestionsToActionChips(
      action_chips::mojom::TabInfoPtr tab,
      std::optional<omnibox::PageVertical> page_vertical,
      base::optional_ref<const SearchSuggestionParser::SuggestResults>
          suggestions) const;

  // Starts a direct remote chrome-ntp-action request for action chips.
  void GenerateActionChipsFromNewEndpoint(
      action_chips::mojom::TabInfoPtr tab_info,
      base::OnceCallback<void(std::vector<action_chips::mojom::ActionChipPtr>)>
          callback);

  // Handles the direct remote chrome-ntp-action response, records request
  // status metrics, and delegates conversion to
  // ConvertSuggestionsToActionChips().
  void GenerateActionChipsFromRemoteResponse(
      base::TimeTicks request_start_time,
      action_chips::mojom::TabInfoPtr tab,
      std::optional<const omnibox::PageVertical> page_vertical,
      base::OnceCallback<void(std::vector<action_chips::mojom::ActionChipPtr>)>
          callback,
      action_chips::RemoteSuggestionsServiceSimple::
          ActionChipSuggestionsResult&& result);

  action_chips::mojom::TabInfoPtr GetCurrentConsentedTabInfo() const;
  std::optional<PendingPrefetchRequest> TakePendingPrefetch();
  void OnPrefetchChipsReady(
      std::optional<SearchSuggestionParser::SuggestResults> chips_results);
  void OnPrefetchChipsTimeout();

  raw_ptr<const TabIdGenerator> tab_id_generator_;
  raw_ptr<const AimEligibilityService> aim_eligibility_service_;
  std::unique_ptr<AutocompleteProviderClient> client_;
  std::unique_ptr<action_chips::RemoteSuggestionsServiceSimple>
      remote_suggestions_service_simple_;
  std::unique_ptr<network::SimpleURLLoader> loader_;
  raw_ptr<content::WebContents> web_contents_;
  base::OneShotTimer prefetch_wait_timer_;
  std::optional<PendingPrefetchRequest> pending_prefetch_;
  base::WeakPtrFactory<ActionChipsGeneratorImpl> weak_factory_{this};
};

#endif  // CHROME_BROWSER_UI_WEBUI_NEW_TAB_PAGE_ACTION_CHIPS_ACTION_CHIPS_GENERATOR_H_
