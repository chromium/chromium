// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_generator.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/containers/fixed_flat_set.h"
#include "base/feature_list.h"
#include "base/functional/bind.h"
#include "base/functional/callback_forward.h"
#include "base/functional/function_ref.h"
#include "base/i18n/char_iterator.h"
#include "base/location.h"
#include "base/logging.h"
#include "base/metrics/histogram_functions.h"
#include "base/rand_util.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "chrome/browser/autocomplete/aim_eligibility_service_factory.h"
#include "chrome/browser/autocomplete/chrome_autocomplete_provider_client.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom-forward.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom-shared.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips.mojom.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_eligibility.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/action_chips_metrics.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/ntp_prefetch_action_chips_coordinator.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/remote_suggestions_service_simple.h"
#include "chrome/browser/ui/webui/new_tab_page/action_chips/tab_id_generator.h"
#include "chrome/grit/generated_resources.h"
#include "components/omnibox/browser/actions/omnibox_action.h"
#include "components/omnibox/browser/aim_eligibility_service.h"
#include "components/omnibox/browser/autocomplete_match_type.h"
#include "components/omnibox/browser/autocomplete_provider.h"
#include "components/omnibox/browser/autocomplete_provider_client.h"
#include "components/omnibox/browser/fusebox_action.mojom.h"
#include "components/omnibox/browser/remote_suggestions_service.h"
#include "components/omnibox/browser/search_suggestion_parser.h"
#include "components/omnibox/browser/suggest_template_info.mojom.h"
#include "components/omnibox/browser/suggest_template_info_mojo_utils.h"
#include "components/omnibox/common/input_state.h"
#include "components/omnibox/common/omnibox_features.h"
#include "components/search/ntp_features.h"
#include "components/strings/grit/components_strings.h"
#include "components/url_formatter/url_formatter.h"
#include "content/public/browser/web_contents.h"
#include "third_party/omnibox_proto/groups.pb.h"
#include "third_party/omnibox_proto/input_type.pb.h"
#include "third_party/omnibox_proto/page_vertical.pb.h"
#include "third_party/omnibox_proto/suggest_inventory.pb.h"
#include "third_party/omnibox_proto/suggest_template_info.pb.h"
#include "third_party/omnibox_proto/tool_mode.pb.h"
#include "third_party/omnibox_proto/types.pb.h"
#include "ui/base/l10n/l10n_util.h"
#include "url/url_util.h"

namespace {
using ::action_chips::RecordActionChipsRequestStatus;
using ::action_chips::RemoteSuggestionsServiceSimple;
using ::action_chips::RemoteSuggestionsServiceSimpleImpl;
using ::action_chips::mojom::ActionChip;
using ::action_chips::mojom::ActionChipPtr;
using ::action_chips::mojom::TabInfo;
using ::action_chips::mojom::TabInfoPtr;
using ::suggest_template_info::mojom::FormattedString;
using ::suggest_template_info::mojom::IconType;
using ::suggest_template_info::mojom::SuggestTemplateInfo;
using ::suggest_template_info::mojom::SuggestTemplateInfoPtr;
using ::tabs::TabInterface;

const size_t kMaxActionChips = 3;

size_t GetMaxNumChips() {
  return static_cast<size_t>(action_chips::IsScaledActionChipsSmallEnabled()
                                 ? ntp_features::kNtpMaxSmallChips.Get()
                                 : kMaxActionChips);
}

bool IsScaledChipsEnabled() {
  return action_chips::IsScaledActionChipsEnabled() ||
         action_chips::IsScaledActionChipsSmallEnabled();
}

// Creates a SuggestTemplateInfoPtr with the given icon and unstyled text. The
// secondary text is null if `secondary_text` is empty.
SuggestTemplateInfoPtr CreateSuggestTemplateInfo(
    IconType type_icon,
    std::u16string primary_text,
    std::u16string secondary_text = std::u16string()) {
  SuggestTemplateInfoPtr suggest_template_info = SuggestTemplateInfo::New();
  suggest_template_info->type_icon = type_icon;
  suggest_template_info->primary_text = FormattedString::New();
  suggest_template_info->primary_text->text = std::move(primary_text);
  if (!secondary_text.empty()) {
    suggest_template_info->secondary_text = FormattedString::New();
    suggest_template_info->secondary_text->text = std::move(secondary_text);
  }
  return suggest_template_info;
}

// Creates a SuggestTemplateInfoPtr from an omnibox::SuggestTemplateInfo.
// Returns nullptr if we cannot handle the proto (e.g., the enum is not
// available on our side).
SuggestTemplateInfoPtr CreateSuggestTemplateInfo(
    const omnibox::SuggestTemplateInfo& suggest_template_info) {
  // The remote endpoint may send the icon type unknown to us.
  // When this occurs, we get the following:
  // - the default value of the enum (when the closed enum is used as in
  //   proto2)
  // - the actual (invalid) value (when the open enum is used)
  if (suggest_template_info.type_icon() ==
          omnibox::SuggestTemplateInfo::ICON_TYPE_UNSPECIFIED ||
      !omnibox::SuggestTemplateInfo::IconType_IsValid(
          suggest_template_info.type_icon())) {
    VLOG(1) << "Invalid icon type is returned from the remote endpoint.";
    return nullptr;
  }

  return suggest_template_info::CreateSuggestTemplateInfo(
      suggest_template_info);
}

// Locally generated chips explicitly request the current click behavior:
// paste the query into the Composebox without submitting it.
void SetPasteAndComposeboxOverrides(
    fusebox_action::mojom::FuseboxAction& action) {
  action.query_action_override =
      fusebox_action::mojom::QueryActionOverride::kPaste;
  action.searchbox_override =
      fusebox_action::mojom::SearchboxOverride::kComposebox;
}

// Create a recent tab chip. The chip by default (in U.S.) would look like the
// following:
// |-------------------------|
// | Ask about previous tab  |
// |  ${title of the tab}    |
// |-------------------------|
ActionChipPtr CreateRecentTabChip(TabInfoPtr tab, std::string_view suggestion) {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->tab = std::move(tab);
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kFavicon,
      !suggestion.empty()
          ? base::UTF8ToUTF16(suggestion)
          : l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_TAB_HEADING_1),
      base::UTF8ToUTF16(chip->tab->title));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

ActionChipPtr CreateDeepSearchChip(std::string_view suggestion) {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kGlobeWithSearchLoop,
      l10n_util::GetStringUTF16(IDS_NTP_COMPOSE_DEEP_SEARCH),
      !suggestion.empty()
          ? base::UTF8ToUTF16(suggestion)
          : l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_DEEP_SEARCH_BODY));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preselected_tool =
      omnibox::TOOL_MODE_DEEP_SEARCH;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateDeepSearchChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (aim_eligibility_service == nullptr ||
      !aim_eligibility_service->IsDeepSearchEligible()) {
    return std::nullopt;
  }
  return CreateDeepSearchChip(suggestion);
}

ActionChipPtr CreateImageCreationChip(std::string_view suggestion) {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kBanana,
      l10n_util::GetStringUTF16(IDS_NTP_COMPOSE_CREATE_IMAGES),
      !suggestion.empty()
          ? base::UTF8ToUTF16(suggestion)
          : l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_CREATE_IMAGE_BODY_1));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preselected_tool =
      omnibox::TOOL_MODE_IMAGE_GEN;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateImageCreationChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (aim_eligibility_service == nullptr ||
      !aim_eligibility_service->IsCreateImagesEligible()) {
    return std::nullopt;
  }
  return CreateImageCreationChip(suggestion);
}

ActionChipPtr CreateStarterChip() {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kSearchLoopWithSparkle,
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_STARTER_HEADING),
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_STARTER_BODY));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preferred_inventory =
      omnibox::SUGGEST_INVENTORY_AIM_CONVERSATION_STARTERS;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateStarterChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (base::FeatureList::IsEnabled(ntp_features::kNtpStarterChip) &&
      aim_eligibility_service &&
      aim_eligibility_service->IsCreateImagesEligible()) {
    return CreateStarterChip();
  }
  return std::nullopt;
}

ActionChipPtr CreateCanvasChip(std::string_view suggestion) {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kDraftSpark,
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_CANVAS_HEADING),
      !suggestion.empty()
          ? base::UTF8ToUTF16(suggestion)
          : l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_CANVAS_BODY));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preselected_tool =
      omnibox::TOOL_MODE_CANVAS;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateCanvasChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (!base::FeatureList::IsEnabled(ntp_features::kNtpNextCanvasChip) ||
      aim_eligibility_service == nullptr ||
      !aim_eligibility_service->IsCanvasEligible()) {
    return std::nullopt;
  }
  return CreateCanvasChip(suggestion);
}

ActionChipPtr CreateBrainstormChip() {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kLightbulb,
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_BRAINSTORM_HEADING));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preferred_inventory =
      omnibox::SUGGEST_INVENTORY_BRAINSTORM;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateBrainstormChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (!IsScaledChipsEnabled()) {
    return std::nullopt;
  }
  return CreateBrainstormChip();
}

ActionChipPtr CreateLearnChip() {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kSchool,
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_HELP_ME_LEARN_HEADING));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preferred_inventory =
      omnibox::SUGGEST_INVENTORY_HELP_ME_LEARN;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateLearnChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (!IsScaledChipsEnabled()) {
    return std::nullopt;
  }
  return CreateLearnChip();
}

ActionChipPtr CreateWriteChip() {
  ActionChipPtr chip = ActionChip::New();
  chip->suggestion = std::string();
  chip->suggest_template_info = CreateSuggestTemplateInfo(
      IconType::kInkPen,
      l10n_util::GetStringUTF16(IDS_NTP_ACTION_CHIP_WRITE_EDIT_HEADING));
  chip->suggest_template_info->fusebox_action =
      fusebox_action::mojom::FuseboxAction::New();
  chip->suggest_template_info->fusebox_action->preferred_inventory =
      omnibox::SUGGEST_INVENTORY_WRITE_OR_EDIT;
  SetPasteAndComposeboxOverrides(*chip->suggest_template_info->fusebox_action);
  return chip;
}

std::optional<ActionChipPtr> CreateWriteChipIfEligible(
    std::string_view suggestion,
    const AimEligibilityService* aim_eligibility_service) {
  if (!IsScaledChipsEnabled()) {
    return std::nullopt;
  }
  return CreateWriteChip();
}

TabInfoPtr CreateTabInfo(const TabIdGenerator& tab_id_generator,
                         const TabInterface& tab) {
  TabInfoPtr tab_info = TabInfo::New();
  tab_info->tab_id = tab_id_generator.GenerateTabHandleId(&tab);
  content::WebContents& contents = *tab.GetContents();
  tab_info->title = base::UTF16ToUTF8(contents.GetTitle());
  tab_info->url = contents.GetLastCommittedURL();
  tab_info->last_active_time = contents.GetLastActiveTime();
  return tab_info;
}

TabInfoPtr CreateTabInfo(const TabIdGenerator& tab_id_generator,
                         base::optional_ref<const TabInterface> tab) {
  return tab.has_value() ? CreateTabInfo(tab_id_generator, *tab) : nullptr;
}

std::vector<ActionChipPtr> CreateChipsForSteadyState(
    TabInfoPtr tab,
    const AimEligibilityService* aim_eligibility_service) {
  std::vector<ActionChipPtr> chips;

  if (!tab.is_null() &&
      ntp_features::kNtpNextShowStaticRecentTabChipParam.Get()) {
    chips.push_back(CreateRecentTabChip(std::move(tab), /*suggestion=*/""));
  }

  using GeneratorFn = const base::FunctionRef<std::optional<ActionChipPtr>(
      std::string_view, const AimEligibilityService*)>;

  // Scaled action chips.
  static const GeneratorFn kScaledGenerators[] = {
      &CreateBrainstormChipIfEligible,
      &CreateLearnChipIfEligible,
      &CreateWriteChipIfEligible,
  };

  // Pre-scaled fallback chips with starter chip and canvas tool.
  static const GeneratorFn kNewGenerators[] = {
      &CreateStarterChipIfEligible,
      &CreateImageCreationChipIfEligible,
      &CreateCanvasChipIfEligible,
      &CreateDeepSearchChipIfEligible,
  };

  // Legacy baseline fallback chips.
  static const GeneratorFn kOldGenerators[] = {
      &CreateDeepSearchChipIfEligible,
      &CreateImageCreationChipIfEligible,
  };

  base::span<const GeneratorFn> generators;
  if (IsScaledChipsEnabled()) {
    generators = kScaledGenerators;
  } else if (base::FeatureList::IsEnabled(ntp_features::kNtpNextCanvasChip) ||
             base::FeatureList::IsEnabled(ntp_features::kNtpStarterChip)) {
    generators = kNewGenerators;
  } else {
    generators = kOldGenerators;
  }

  const size_t max_num_chips = GetMaxNumChips();
  for (const GeneratorFn generator : generators) {
    if (chips.size() >= max_num_chips) {
      break;
    }
    if (std::optional<ActionChipPtr> chip =
            generator(/*suggestion=*/"", aim_eligibility_service)) {
      chips.push_back(std::move(*chip));
    }
  }
  return chips;
}

struct ParsedActionChipData {
  SuggestTemplateInfoPtr suggest_template_info;
  omnibox::GroupId group_id;
};

std::optional<ParsedActionChipData> ExtractActionChipData(
    const SearchSuggestionParser::SuggestResult& suggestion,
    std::optional<const omnibox::PageVertical> page_vertical) {
  if (suggestion.suggest_type() != omnibox::SuggestType::TYPE_FUSEBOX_ACTION) {
    VLOG(1) << "Skipping a suggestion whose suggest type was: "
            << suggestion.suggest_type();
    return std::nullopt;
  }

  if (!suggestion.suggestion_group_id().has_value() ||
      suggestion.suggestion_group_id().value() == omnibox::GROUP_INVALID) {
    VLOG(1) << "A suggestion did not have a valid group ID. Its "
               "match_contents was: "
            << suggestion.match_contents();
    return std::nullopt;
  }
  if (!suggestion.suggest_template_info().has_value()) {
    VLOG(1) << "A suggestion did not have a SuggestTemplateInfo. Its "
               "match_contents was: "
            << suggestion.match_contents();
    return std::nullopt;
  }
  SuggestTemplateInfoPtr mojom_suggest_template_info =
      CreateSuggestTemplateInfo(*suggestion.suggest_template_info());
  if (mojom_suggest_template_info.is_null()) {
    return std::nullopt;
  }
  omnibox::GroupId group_id = suggestion.suggestion_group_id().value();

  return ParsedActionChipData{std::move(mojom_suggest_template_info), group_id};
}

}  // namespace

ActionChipsGeneratorImpl::PendingPrefetchRequest::PendingPrefetchRequest(
    TabInfoPtr tab_info,
    base::OnceCallback<void(std::vector<ActionChipPtr>)> callback)
    : tab_info(std::move(tab_info)), callback(std::move(callback)) {}

ActionChipsGeneratorImpl::PendingPrefetchRequest::PendingPrefetchRequest(
    PendingPrefetchRequest&&) noexcept = default;

ActionChipsGeneratorImpl::PendingPrefetchRequest&
ActionChipsGeneratorImpl::PendingPrefetchRequest::operator=(
    PendingPrefetchRequest&&) noexcept = default;

ActionChipsGeneratorImpl::PendingPrefetchRequest::~PendingPrefetchRequest() =
    default;

ActionChipsGeneratorImpl::ActionChipsGeneratorImpl(
    Profile* profile,
    content::WebContents* web_contents)
    : tab_id_generator_(TabIdGeneratorImpl::Get()),
      aim_eligibility_service_(
          AimEligibilityServiceFactory::GetForProfile(profile)),
      client_(std::make_unique<ChromeAutocompleteProviderClient>(profile)),
      remote_suggestions_service_simple_(
          std::make_unique<RemoteSuggestionsServiceSimpleImpl>(client_.get())),
      web_contents_(web_contents) {}

ActionChipsGeneratorImpl::ActionChipsGeneratorImpl(
    const TabIdGenerator* tab_id_generator,
    const AimEligibilityService* aim_eligibility_service,
    std::unique_ptr<AutocompleteProviderClient> client,
    std::unique_ptr<RemoteSuggestionsServiceSimple>
        remote_suggestions_service_simple,
    content::WebContents* web_contents)
    : tab_id_generator_(tab_id_generator),
      aim_eligibility_service_(aim_eligibility_service),
      client_(std::move(client)),
      remote_suggestions_service_simple_(
          std::move(remote_suggestions_service_simple)),
      web_contents_(web_contents) {}

ActionChipsGeneratorImpl::~ActionChipsGeneratorImpl() = default;

void ActionChipsGeneratorImpl::GenerateActionChips(
    base::optional_ref<const TabInterface> tab,
    base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
  // Cancel any existing chips generation (direct request or prefetch wait).
  loader_.reset();
  TakePendingPrefetch();

  if (ntp_features::kNtpNextShowStaticTextParam.Get() ||
      (action_chips::IsScaledActionChipsEnabled() &&
       ntp_features::kNtpScaledActionChipsShowFallback.Get())) {
    std::move(callback).Run(CreateChipsForSteadyState(
        CreateTabInfo(*tab_id_generator_, tab), aim_eligibility_service_));
    return;
  }

  TabInfoPtr tab_info = CreateTabInfo(
      *tab_id_generator_,
      client_->IsPersonalizedUrlDataCollectionActive() ? tab : std::nullopt);

  if (base::FeatureList::IsEnabled(omnibox::kZeroSuggestPrefetchActionChips) &&
      web_contents_) {
    // Store the pending request before calling RequestActionChips() because
    // the coordinator may invoke OnPrefetchChipsReady() synchronously (kReady).
    pending_prefetch_.emplace(std::move(tab_info), std::move(callback));
    auto weak_this = weak_factory_.GetWeakPtr();
    const bool handled =
        action_chips::NtpPrefetchActionChipsCoordinator::
            GetOrCreateForWebContents(web_contents_)
                ->RequestActionChips(base::BindOnce(
                    &ActionChipsGeneratorImpl::OnPrefetchChipsReady,
                    weak_this));
    if (!weak_this) {
      return;
    }
    if (handled) {
      if (pending_prefetch_.has_value()) {
        prefetch_wait_timer_.Start(
            FROM_HERE, action_chips::GetActionChipsSuggestTimeout(), this,
            &ActionChipsGeneratorImpl::OnPrefetchChipsTimeout);
      }
      return;
    }
    if (auto pending = TakePendingPrefetch()) {
      GenerateActionChipsFromNewEndpoint(std::move(pending->tab_info),
                                         std::move(pending->callback));
    }
    return;
  }

  GenerateActionChipsFromNewEndpoint(std::move(tab_info), std::move(callback));
}

void ActionChipsGeneratorImpl::GenerateActionChipsFromNewEndpoint(
    TabInfoPtr tab_info,
    base::OnceCallback<void(std::vector<ActionChipPtr>)> callback) {
  std::optional<std::u16string> title;
  std::optional<GURL> url;
  if (tab_info) {
    title = base::UTF8ToUTF16(tab_info->title);
    url = tab_info->url;
  }
  std::optional<omnibox::PageVertical> page_vertical;
  const base::TimeTicks request_start_time = base::TimeTicks::Now();
  const std::vector<omnibox::ToolKey> allowed_tools =
      aim_eligibility_service_ ? aim_eligibility_service_->GetAllowedTools()
                               : std::vector<omnibox::ToolKey>{};
  const std::vector<omnibox::InputType> allowed_inputs =
      aim_eligibility_service_ ? aim_eligibility_service_->GetAllowedInputs()
                               : std::vector<omnibox::InputType>{};
  loader_ = remote_suggestions_service_simple_->GetActionChipSuggestions(
      title, url, allowed_tools, allowed_inputs, page_vertical,
      base::BindOnce(
          &ActionChipsGeneratorImpl::GenerateActionChipsFromRemoteResponse,
          this->weak_factory_.GetWeakPtr(), request_start_time,
          std::move(tab_info), page_vertical, std::move(callback)));
}

TabInfoPtr ActionChipsGeneratorImpl::GetCurrentConsentedTabInfo() const {
  if (!web_contents_) {
    return nullptr;
  }
  Profile* profile =
      Profile::FromBrowserContext(web_contents_->GetBrowserContext());
  return CreateTabInfo(*tab_id_generator_,
                       action_chips::GetConsentedRecentTab(
                           profile, client_.get(), web_contents_));
}

std::optional<ActionChipsGeneratorImpl::PendingPrefetchRequest>
ActionChipsGeneratorImpl::TakePendingPrefetch() {
  prefetch_wait_timer_.Stop();
  return std::exchange(pending_prefetch_, std::nullopt);
}

void ActionChipsGeneratorImpl::OnPrefetchChipsReady(
    std::optional<SearchSuggestionParser::SuggestResults> chips_results) {
  auto pending = TakePendingPrefetch();
  if (!pending) {
    return;
  }

  // TODO(crbug.com/601540097): Split coordinator skipped vs. network-failed
  // handling so network failures fall back to steady-state chips directly
  // instead of starting a second direct request.
  if (!chips_results.has_value()) {
    GenerateActionChipsFromNewEndpoint(GetCurrentConsentedTabInfo(),
                                       std::move(pending->callback));
    return;
  }

  std::move(pending->callback)
      .Run(ConvertSuggestionsToActionChips(std::move(pending->tab_info),
                                           /*page_vertical=*/std::nullopt,
                                           *chips_results));
}

void ActionChipsGeneratorImpl::OnPrefetchChipsTimeout() {
  auto pending = TakePendingPrefetch();
  if (!pending) {
    return;
  }
  std::move(pending->callback)
      .Run(CreateChipsForSteadyState(GetCurrentConsentedTabInfo(),
                                     aim_eligibility_service_));
}

std::vector<ActionChipPtr>
ActionChipsGeneratorImpl::ConvertSuggestionsToActionChips(
    TabInfoPtr tab,
    std::optional<omnibox::PageVertical> page_vertical,
    base::optional_ref<const SearchSuggestionParser::SuggestResults>
        suggestions) const {
  std::vector<ActionChipPtr> chips;
  if (suggestions.has_value()) {
    const size_t max_num_chips = GetMaxNumChips();
    for (const auto& suggestion : *suggestions) {
      if (chips.size() >= max_num_chips) {
        break;
      }
      std::optional<ParsedActionChipData> parsed_data =
          ExtractActionChipData(suggestion, page_vertical);
      if (!parsed_data.has_value()) {
        continue;
      }

      ActionChipPtr chip = ActionChip::New();
      chip->suggest_template_info =
          std::move(parsed_data->suggest_template_info);

      chip->suggestion = base::UTF16ToUTF8(suggestion.suggestion());
      if (parsed_data->group_id ==
          omnibox::GROUP_AI_MODE_CONTEXTUAL_SEARCH_ACTION) {
        if (tab) {
          chip->tab = tab->Clone();
        }
      }
      chips.push_back(std::move(chip));
    }
  }

  // Fall back to steady-state chips if the remote response did not yield any
  // valid chips.
  if (chips.empty()) {
    return CreateChipsForSteadyState(std::move(tab), aim_eligibility_service_);
  }
  return chips;
}

void ActionChipsGeneratorImpl::GenerateActionChipsFromRemoteResponse(
    base::TimeTicks request_start_time,
    TabInfoPtr tab,
    std::optional<const omnibox::PageVertical> page_vertical,
    base::OnceCallback<void(std::vector<ActionChipPtr>)> callback,
    RemoteSuggestionsServiceSimple::ActionChipSuggestionsResult&& result) {
  RecordActionChipsRequestStatus(result,
                                 base::TimeTicks::Now() - request_start_time);

  const base::optional_ref<const SearchSuggestionParser::SuggestResults>
      suggestions =
          result.has_value()
              ? base::optional_ref<
                    const SearchSuggestionParser::SuggestResults>(*result)
              : std::nullopt;
  std::move(callback).Run(ConvertSuggestionsToActionChips(
      std::move(tab), page_vertical, suggestions));
}
