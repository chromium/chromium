// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "chrome/browser/ui/webui/signin/batch_upload_handler.h"

#include <variant>

#include "base/check_deref.h"
#include "base/containers/flat_set.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/to_string.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/webui/signin/batch_upload/batch_upload.mojom.h"
#include "chrome/browser/ui/webui/signin/signin_utils.h"
#include "chrome/grit/generated_resources.h"
#include "components/signin/public/identity_manager/account_info.h"
#include "components/sync/base/data_type.h"
#include "components/sync/service/local_data_description.h"
#include "net/base/url_util.h"
#include "ui/base/l10n/l10n_util.h"
#include "ui/base/ui_base_features.h"
#include "url/gurl.h"
#include "url/url_constants.h"

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
#include "base/functional/bind.h"
#include "chrome/browser/device_reauth/chrome_device_authenticator_factory.h"
#include "components/device_reauth/device_authenticator.h"
#endif

namespace {

constexpr char kFolderIconUrl[] =
    "chrome://resources/images/icon_folder_open.svg";
constexpr char kFolderOldIconUrl[] =
    "chrome://resources/images/icon_folder_open_old.svg";

// The subtitle of the dialog depends on which type of data is shown and the
// number of different types.
// If the first type represents a "hero" type, it will have a specific treatment
// with a different string. In addition if other types exists as well, it will
// add to its string the "and other items" part. Currently the only "hero" type
// available is passwords.
// If the first type is not a "hero" type, then simply items will be mentioned
// in the subtitle.
// All strings take into account the plural aspect based on the count. The count
// is either the "hero" type count if applicable, or the total item count in the
// generic case.
std::string ComputeBatchUploadSubtitle(syncer::DataType first_type,
                                       size_t first_type_item_count,
                                       size_t number_of_types,
                                       size_t total_item_count) {
  // Check for the "hero" type availability.
  if (first_type == syncer::DataType::PASSWORDS) {
    if (number_of_types > 1) {
      // Returns "passwords + other items" combo string.
      return l10n_util::GetPluralStringFUTF8(
          IDS_BATCH_UPLOAD_SUBTITLE_DESCRIPTION_PASSWORDS_COMBO_WITH_DEDUPLICATION,
          first_type_item_count);
    }
    // Returns the passwords only string.
    return l10n_util::GetPluralStringFUTF8(
        IDS_BATCH_UPLOAD_SUBTITLE_DESCRIPTION_PASSWORDS_WITH_DEDUPLICATION,
        first_type_item_count);
  }

  if (first_type == syncer::DataType::BOOKMARKS) {
    if (number_of_types > 1) {
      // Returns "bookmarks + other items" combo string.
      return l10n_util::GetPluralStringFUTF8(
          IDS_BATCH_UPLOAD_SUBTITLE_DESCRIPTION_BOOKMARKS_COMBO_WITH_DEDUPLICATION,
          first_type_item_count);
    }
    // Returns the bookmarks only string.
    return l10n_util::GetPluralStringFUTF8(
        IDS_BATCH_UPLOAD_SUBTITLE_DESCRIPTION_BOOKMARKS_WITH_DEDUPLICATION,
        first_type_item_count);
  }

  // Returns the generic items string.
  return l10n_util::GetPluralStringFUTF8(
      IDS_BATCH_UPLOAD_SUBTITLE_DESCRIPTION_ITEMS_WITH_DEDUPLICATION,
      total_item_count);
}

GURL ComputeIconUrl(const syncer::LocalDataItemModel::Icon& icon) {
  if (std::holds_alternative<syncer::LocalDataItemModel::NoIcon>(icon)) {
    return GURL();
  }

  if (const GURL* page_url =
          std::get_if<syncer::LocalDataItemModel::PageUrlIcon>(&icon)) {
    // Icons that have the data:// scheme can be used as-is (e.g. base64 icons
    // for extensions).
    if (page_url->SchemeIs(url::kDataScheme)) {
      return *page_url;
    }

    // Add the http:// scheme if a scheme is not already present.
    GURL::Replacements replace_scheme;
    replace_scheme.SetSchemeStr(url::kHttpScheme);
    GURL page_url_with_scheme =
        page_url->has_scheme() ? *page_url
                               : page_url->ReplaceComponents(replace_scheme);

    // Build up the final chrome://favicon2 URL. See `chrome::FaviconUrlFormat`.
    GURL favicon_url("chrome://favicon2/");
    favicon_url = net::AppendQueryParameter(favicon_url, "pageUrl",
                                            page_url_with_scheme.spec());
    favicon_url = net::AppendQueryParameter(favicon_url, "size", "24");
    favicon_url = net::AppendQueryParameter(favicon_url, "scaleFactor", "1x");
    return favicon_url;
  }

  if (std::holds_alternative<syncer::LocalDataItemModel::FolderIcon>(icon)) {
    return GURL(features::IsWebUIRoundedIconsEnabled() ? kFolderIconUrl
                                                       : kFolderOldIconUrl);
  }

  NOTREACHED() << "Unsupported icon type, index: " << icon.index();
}

}  // namespace

BatchUploadHandler::BatchUploadHandler(
    mojo::PendingReceiver<batch_upload::mojom::PageHandler> receiver,
    mojo::PendingRemote<batch_upload::mojom::Page> page,
    const AccountInfo& account_info,
    Profile* profile,
    std::vector<syncer::LocalDataDescription> local_data_description_list,
    base::RepeatingCallback<void(int)> update_view_height_callback,
    base::RepeatingCallback<void(bool)> allow_web_view_input_callback,
    BatchUploadSelectedDataTypeItemsCallback completion_callback)
    : profile_(CHECK_DEREF(profile)),
      local_data_description_list_(std::move(local_data_description_list)),
      update_view_height_callback_(update_view_height_callback),
      allow_web_view_input_callback_(allow_web_view_input_callback),
      completion_callback_(std::move(completion_callback)),
      receiver_(this, std::move(receiver)),
      page_(std::move(page)) {
  page_->SendBatchUploadData(ConstructMojoBatchUploadData(account_info));
}

BatchUploadHandler::~BatchUploadHandler() {
  weak_ptr_factory_.InvalidateWeakPtrs();
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  if (device_authenticator_) {
    device_authenticator_->Cancel();
    device_authenticator_.reset();
  }
#endif
}

void BatchUploadHandler::UpdateViewHeight(uint32_t height) {
  if (!completion_callback_) {
    return;
  }
  update_view_height_callback_.Run(base::saturated_cast<int>(height));
}

void BatchUploadHandler::Close() {
  if (!completion_callback_) {
    return;
  }

  weak_ptr_factory_.InvalidateWeakPtrs();
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  if (device_authenticator_) {
    device_authenticator_->Cancel();
    device_authenticator_.reset();
  }
#endif

  // Clear state before invoking `completion_callback_`, which may synchronously
  // destroy `this`.
  local_data_description_list_.clear();
  internal_data_item_id_mapping_list_.clear();
  auto completion_callback = std::move(completion_callback_);
  std::move(completion_callback).Run({});
}

void BatchUploadHandler::SaveToAccount(
    const std::vector<std::vector<int32_t>>& ids_to_move) {
  if (!completion_callback_) {
    return;
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // Ignore concurrent requests while an asynchronous device authentication
  // prompt is already in flight.
  if (device_authenticator_) {
    return;
  }
#endif

  std::optional<std::map<syncer::DataType,
                         std::vector<syncer::LocalDataItemModel::DataId>>>
      ret_ids_to_move = ValidateAndMapSelectedIds(ids_to_move);
  if (!ret_ids_to_move.has_value()) {
    return;
  }

#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  // Only show reauth if passwords are selected to be saved. Passwords is the
  // only data type that needs authentication.
  auto it = ret_ids_to_move->find(syncer::PASSWORDS);
  bool should_show_reauth = it != ret_ids_to_move->end() && !it->second.empty();
  if (should_show_reauth) {
    // Disable all inputs in the view during reauth.
    allow_web_view_input_callback_.Run(false);

    device_reauth::DeviceAuthParams params(
        base::Seconds(0),
        device_reauth::DeviceAuthSource::kSettingsBatchUpload);

    device_authenticator_ = ChromeDeviceAuthenticatorFactory::GetForProfile(
        &profile_.get(), params);

    // Show authentication before proceeding with the save to account.
    device_authenticator_->AuthenticateWithMessage(
        l10n_util::GetStringUTF16(
            IDS_PASSWORDS_PAGE_COPY_AUTHENTICATION_PROMPT_BIOMETRIC_SUFFIX),
        base::BindOnce(&BatchUploadHandler::OnSaveToAccountRequestReady,
                       weak_ptr_factory_.GetWeakPtr(),
                       std::move(*ret_ids_to_move)));
    return;
  }
#endif

  // Proceed directly without reauth and allowing data to be saved.
  OnSaveToAccountRequestReady(std::move(*ret_ids_to_move), /*allowed=*/true);
}

std::optional<
    std::map<syncer::DataType, std::vector<syncer::LocalDataItemModel::DataId>>>
BatchUploadHandler::ValidateAndMapSelectedIds(
    const std::vector<std::vector<int32_t>>& ids_to_move) {
  CHECK_EQ(local_data_description_list_.size(),
           internal_data_item_id_mapping_list_.size());
  if (ids_to_move.size() != local_data_description_list_.size()) {
    receiver_.ReportBadMessage(
        "Mismatched section count in SaveToAccount request.");
    return std::nullopt;
  }

  // Convert `ids_to_move` ids from `int32_t` to
  // `LocalDataItemModel::DataId` using
  // `internal_data_item_id_mapping_list_`.
  std::map<syncer::DataType, std::vector<syncer::LocalDataItemModel::DataId>>
      ret_ids_to_move;
  bool has_selected_items = false;
  for (size_t i = 0; i < ids_to_move.size(); ++i) {
    const std::map<InternalId, syncer::LocalDataItemModel::DataId>&
        internal_data_item_id_mapping = internal_data_item_id_mapping_list_[i];
    if (ids_to_move[i].size() > internal_data_item_id_mapping.size()) {
      receiver_.ReportBadMessage("Too many item IDs in SaveToAccount request.");
      return std::nullopt;
    }

    if (base::flat_set<int32_t>(ids_to_move[i]).size() !=
        ids_to_move[i].size()) {
      receiver_.ReportBadMessage("Duplicate item ID in SaveToAccount request.");
      return std::nullopt;
    }

    std::vector<syncer::LocalDataItemModel::DataId> section_ids;
    section_ids.reserve(ids_to_move[i].size());
    for (int32_t id : ids_to_move[i]) {
      const InternalId internal_item_id(id);
      auto mapping_it = internal_data_item_id_mapping.find(internal_item_id);
      if (mapping_it == internal_data_item_id_mapping.end()) {
        receiver_.ReportBadMessage("Invalid item ID in SaveToAccount request.");
        return std::nullopt;
      }
      section_ids.push_back(mapping_it->second);
    }
    if (!section_ids.empty()) {
      has_selected_items = true;
    }
    ret_ids_to_move.insert_or_assign(local_data_description_list_[i].type,
                                     std::move(section_ids));
  }

  if (!has_selected_items) {
    receiver_.ReportBadMessage("No items selected in SaveToAccount request.");
    return std::nullopt;
  }

  return ret_ids_to_move;
}

void BatchUploadHandler::OnSaveToAccountRequestReady(
    std::map<syncer::DataType, std::vector<syncer::LocalDataItemModel::DataId>>
        ids_to_move,
    bool allowed) {
#if BUILDFLAG(IS_MAC) || BUILDFLAG(IS_WIN)
  device_authenticator_.reset();
#endif

  if (!completion_callback_) {
    return;
  }

  // Reset the view inputs in all cases.
  allow_web_view_input_callback_.Run(true);

  // If not allowed do not proceed, but do not close the dialog as well to give
  // another opportunity to the user without losing his choices.
  if (!allowed) {
    return;
  }

  weak_ptr_factory_.InvalidateWeakPtrs();
  local_data_description_list_.clear();
  internal_data_item_id_mapping_list_.clear();
  auto completion_callback = std::move(completion_callback_);
  std::move(completion_callback).Run(std::move(ids_to_move));
}

batch_upload::mojom::BatchUploadDataPtr
BatchUploadHandler::ConstructMojoBatchUploadData(
    const AccountInfo& account_info) {
  CHECK(!account_info.IsEmpty());
  CHECK(!local_data_description_list_.empty());

  batch_upload::mojom::BatchUploadAccountInfoPtr account_info_mojo =
      batch_upload::mojom::BatchUploadAccountInfo::New();
  account_info_mojo->email = account_info.GetEmail();
  account_info_mojo->data_picture_url =
      signin::GetAccountPictureUrl(account_info);

  size_t total_item_count = 0;
  std::vector<batch_upload::mojom::DataContainerPtr> data_containers_mojo;
  for (const auto& local_data_description : local_data_description_list_) {
    CHECK(!local_data_description.local_data_models.empty());

    std::map<InternalId, syncer::LocalDataItemModel::DataId>&
        internal_data_item_id_mapping =
            internal_data_item_id_mapping_list_.emplace_back();

    batch_upload::mojom::DataContainerPtr data_container_mojo =
        batch_upload::mojom::DataContainer::New();
    // TODO(crbug.com/372450941): Adadpt the mojo variable name.
    data_container_mojo->section_title =
        base::ToString(GetTypeSectionTitleId(local_data_description.type));
    if (local_data_description.type == syncer::DataType::THEMES) {
      CHECK_EQ(local_data_description.local_data_models.size(), 1u)
          << "Themes only expects to show the currently used theme";
      data_container_mojo->is_theme = true;
    }

    InternalId current_id = InternalId(0);
    for (const auto& data_item : local_data_description.local_data_models) {
      batch_upload::mojom::DataItemPtr data_item_mojo =
          batch_upload::mojom::DataItem::New();
      // Increment the Id everytime to have a unique id per data type.
      current_id = BatchUploadHandler::InternalId(current_id.value() + 1);
      // Store the internal Id mapping to the real item id and use the internal
      // mapping in the Mojo model.
      internal_data_item_id_mapping.insert_or_assign(current_id, data_item.id);
      data_item_mojo->id = current_id.value();
      data_item_mojo->icon_url = ComputeIconUrl(data_item.icon).spec();
      data_item_mojo->title = data_item.title;
      data_item_mojo->subtitle = data_item.subtitle;

      data_container_mojo->data_items.push_back(std::move(data_item_mojo));
    }
    data_containers_mojo.push_back(std::move(data_container_mojo));

    total_item_count += local_data_description.local_data_models.size();
  }

  batch_upload::mojom::BatchUploadDataPtr batch_upload_mojo =
      batch_upload::mojom::BatchUploadData::New();

  batch_upload_mojo->account_info = std::move(account_info_mojo);
  batch_upload_mojo->dialog_subtitle = ComputeBatchUploadSubtitle(
      /*first_type=*/local_data_description_list_[0].type,
      /*first_type_item_count=*/
      local_data_description_list_[0].local_data_models.size(),
      local_data_description_list_.size(), total_item_count);
  batch_upload_mojo->data_containers = std::move(data_containers_mojo);

  return batch_upload_mojo;
}

int BatchUploadHandler::GetTypeSectionTitleId(syncer::DataType type) {
  switch (type) {
    case syncer::DataType::PASSWORDS:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_PASSWORDS;
    case syncer::DataType::BOOKMARKS:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_BOOKMARKS;
    case syncer::DataType::READING_LIST:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_READING_LIST;
    case syncer::DataType::CONTACT_INFO:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_ADDRESSES;
    case syncer::DataType::EXTENSIONS:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_EXTENSIONS;
    case syncer::DataType::THEMES:
      return IDS_BATCH_UPLOAD_SECTION_TITLE_THEMES_WITH_DESCRIPTION;
    default:
      NOTREACHED();
  }
}
