// Copyright 2012 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/sync/protocol/proto_value_conversions.h"

#include <memory>
#include <string>
#include <utility>

#include "base/base64.h"
#include "base/strings/string_number_conversions.h"
#include "base/time/time.h"
#include "base/values.h"
#include "components/sync/base/data_type.h"
#include "components/sync/base/unique_position.h"
#include "components/sync/protocol/app_setting_specifics.pb.h"
#include "components/sync/protocol/app_specifics.pb.h"
#include "components/sync/protocol/autofill_specifics.pb.h"
#include "components/sync/protocol/bookmark_specifics.pb.h"
#include "components/sync/protocol/collaboration_group_specifics.pb.h"
#include "components/sync/protocol/contact_info_specifics.pb.h"
#include "components/sync/protocol/cookie_specifics.pb.h"
#include "components/sync/protocol/data_type_progress_marker.pb.h"
#include "components/sync/protocol/device_info_specifics.pb.h"
#include "components/sync/protocol/encryption.pb.h"
#include "components/sync/protocol/entity_specifics.pb.h"
#include "components/sync/protocol/extension_setting_specifics.pb.h"
#include "components/sync/protocol/extension_specifics.pb.h"
#include "components/sync/protocol/gemini_thread_specifics.pb.h"
#include "components/sync/protocol/managed_user_setting_specifics.pb.h"
#include "components/sync/protocol/nigori_specifics.pb.h"
#include "components/sync/protocol/os_preference_specifics.pb.h"
#include "components/sync/protocol/os_priority_preference_specifics.pb.h"
#include "components/sync/protocol/password_sharing_invitation_specifics.pb.h"
#include "components/sync/protocol/password_specifics.pb.h"
#include "components/sync/protocol/preference_specifics.pb.h"
#include "components/sync/protocol/priority_preference_specifics.pb.h"
#include "components/sync/protocol/product_comparison_specifics.pb.h"
#include "components/sync/protocol/search_engine_specifics.pb.h"
#include "components/sync/protocol/session_specifics.pb.h"
#include "components/sync/protocol/sharing_message_specifics.pb.h"
#include "components/sync/protocol/sync.pb.h"
#include "components/sync/protocol/sync_entity.pb.h"
#include "components/sync/protocol/theme_specifics.pb.h"
#include "components/sync/protocol/typed_url_specifics.pb.h"
#include "components/sync/protocol/wifi_configuration_specifics.pb.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"

namespace syncer {
namespace {

using ::testing::Eq;
using ::testing::Not;
using ::testing::Optional;
using ::testing::Pointee;

// Keep this file in sync with the .proto files in this directory.

#define DEFINE_SPECIFICS_TO_VALUE_TEST(Key)                         \
  TEST(ProtoValueConversionsTest, Proto_##Key##_SpecificsToValue) { \
    sync_pb::EntitySpecifics specifics;                             \
    specifics.mutable_##Key();                                      \
    base::Value value = EntitySpecificsToValue(specifics);          \
    ASSERT_TRUE(value.is_dict());                                   \
    EXPECT_EQ(1u, value.GetDict().size());                          \
  }

// We'd also like to check if we changed any field in our messages. However,
// that's hard to do: sizeof could work, but it's platform-dependent.
// default_instance().ByteSizeLong() won't change for most changes, since most
// of our fields are optional. So we just settle for comments in the proto
// files.

DEFINE_SPECIFICS_TO_VALUE_TEST(encrypted)

static_assert(64 == syncer::GetNumDataTypes(),
              "When adding a new field, add a DEFINE_SPECIFICS_TO_VALUE_TEST "
              "for your field below, and optionally a test for the specific "
              "conversions.");

// keep-sorted start
DEFINE_SPECIFICS_TO_VALUE_TEST(account_setting)
DEFINE_SPECIFICS_TO_VALUE_TEST(ai_thread)
DEFINE_SPECIFICS_TO_VALUE_TEST(app)
DEFINE_SPECIFICS_TO_VALUE_TEST(app_list)
DEFINE_SPECIFICS_TO_VALUE_TEST(app_setting)
DEFINE_SPECIFICS_TO_VALUE_TEST(arc_package)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_entity_suppression)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_profile)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_valuable)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_valuable_metadata)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_wallet)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_wallet_credential)
DEFINE_SPECIFICS_TO_VALUE_TEST(autofill_wallet_usage)
DEFINE_SPECIFICS_TO_VALUE_TEST(bookmark)
DEFINE_SPECIFICS_TO_VALUE_TEST(collaboration_group)
DEFINE_SPECIFICS_TO_VALUE_TEST(contact_info)
DEFINE_SPECIFICS_TO_VALUE_TEST(contextual_task)
DEFINE_SPECIFICS_TO_VALUE_TEST(cookie)
DEFINE_SPECIFICS_TO_VALUE_TEST(device_info)
DEFINE_SPECIFICS_TO_VALUE_TEST(dictionary)
DEFINE_SPECIFICS_TO_VALUE_TEST(encrypted_tab_context_container)
DEFINE_SPECIFICS_TO_VALUE_TEST(encrypted_tab_context_item)
DEFINE_SPECIFICS_TO_VALUE_TEST(extension)
DEFINE_SPECIFICS_TO_VALUE_TEST(extension_setting)
DEFINE_SPECIFICS_TO_VALUE_TEST(gemini_thread)
DEFINE_SPECIFICS_TO_VALUE_TEST(history)
DEFINE_SPECIFICS_TO_VALUE_TEST(history_delete_directive)
DEFINE_SPECIFICS_TO_VALUE_TEST(incoming_password_sharing_invitation)
DEFINE_SPECIFICS_TO_VALUE_TEST(journey)
DEFINE_SPECIFICS_TO_VALUE_TEST(managed_user_setting)
DEFINE_SPECIFICS_TO_VALUE_TEST(nigori)
DEFINE_SPECIFICS_TO_VALUE_TEST(notebook)
DEFINE_SPECIFICS_TO_VALUE_TEST(os_preference)
DEFINE_SPECIFICS_TO_VALUE_TEST(os_priority_preference)
DEFINE_SPECIFICS_TO_VALUE_TEST(outgoing_password_sharing_invitation)
DEFINE_SPECIFICS_TO_VALUE_TEST(password)
DEFINE_SPECIFICS_TO_VALUE_TEST(preference)
DEFINE_SPECIFICS_TO_VALUE_TEST(printer)
DEFINE_SPECIFICS_TO_VALUE_TEST(printers_authorization_server)
DEFINE_SPECIFICS_TO_VALUE_TEST(priority_preference)
DEFINE_SPECIFICS_TO_VALUE_TEST(product_comparison)
DEFINE_SPECIFICS_TO_VALUE_TEST(reading_list)
DEFINE_SPECIFICS_TO_VALUE_TEST(saved_tab_group)
DEFINE_SPECIFICS_TO_VALUE_TEST(search_engine)
DEFINE_SPECIFICS_TO_VALUE_TEST(security_event)
DEFINE_SPECIFICS_TO_VALUE_TEST(send_tab_to_self)
DEFINE_SPECIFICS_TO_VALUE_TEST(session)
DEFINE_SPECIFICS_TO_VALUE_TEST(shared_comment)
DEFINE_SPECIFICS_TO_VALUE_TEST(shared_tab_group_account_data)
DEFINE_SPECIFICS_TO_VALUE_TEST(shared_tab_group_data)
DEFINE_SPECIFICS_TO_VALUE_TEST(sharing_message)
DEFINE_SPECIFICS_TO_VALUE_TEST(skill)
DEFINE_SPECIFICS_TO_VALUE_TEST(theme)
DEFINE_SPECIFICS_TO_VALUE_TEST(theme_android)
DEFINE_SPECIFICS_TO_VALUE_TEST(theme_ios)
DEFINE_SPECIFICS_TO_VALUE_TEST(typed_url)
DEFINE_SPECIFICS_TO_VALUE_TEST(user_consent)
DEFINE_SPECIFICS_TO_VALUE_TEST(user_event)
DEFINE_SPECIFICS_TO_VALUE_TEST(wallet_metadata)
DEFINE_SPECIFICS_TO_VALUE_TEST(web_app)
DEFINE_SPECIFICS_TO_VALUE_TEST(webauthn_credential)
DEFINE_SPECIFICS_TO_VALUE_TEST(wifi_configuration)
DEFINE_SPECIFICS_TO_VALUE_TEST(workspace_desk)
// keep-sorted end

TEST(ProtoValueConversionsTest, AutofillWalletSpecificsToValue) {
  sync_pb::AutofillWalletSpecifics specifics;
  specifics.mutable_masked_card()->set_name_on_card("Igloo");
  specifics.mutable_address()->set_recipient_name("John");
  specifics.mutable_customer_data()->set_id("123456");
  specifics.mutable_cloud_token_data()->set_masked_card_id("1111");
  specifics.mutable_payment_instrument()->set_instrument_id(12345);
  specifics.mutable_payment_instrument_creation_option()->set_id("def");

  specifics.set_type(sync_pb::AutofillWalletSpecifics::UNKNOWN);
  base::DictValue value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(sync_pb::AutofillWalletSpecifics::MASKED_CREDIT_CARD);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_TRUE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(sync_pb::AutofillWalletSpecifics::POSTAL_ADDRESS);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_TRUE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(sync_pb::AutofillWalletSpecifics::CUSTOMER_DATA);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_TRUE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(
      sync_pb::AutofillWalletSpecifics::CREDIT_CARD_CLOUD_TOKEN_DATA);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_TRUE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(sync_pb::AutofillWalletSpecifics::PAYMENT_INSTRUMENT);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_TRUE(value.contains("payment_instrument"));
  EXPECT_FALSE(value.contains("payment_instrument_creation_option"));

  specifics.set_type(
      sync_pb::AutofillWalletSpecifics::PAYMENT_INSTRUMENT_CREATION_OPTION);
  value = AutofillWalletSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.contains("masked_card"));
  EXPECT_FALSE(value.contains("address"));
  EXPECT_FALSE(value.contains("customer_data"));
  EXPECT_FALSE(value.contains("cloud_token_data"));
  EXPECT_FALSE(value.contains("payment_instrument"));
  EXPECT_TRUE(value.contains("payment_instrument_creation_option"));
}

TEST(ProtoValueConversionsTest, BookmarkSpecificsData) {
  const base::Time creation_time(base::Time::Now());
  const std::string icon_url = "http://www.google.com/favicon.ico";
  sync_pb::BookmarkSpecifics specifics;
  specifics.set_creation_time_us(creation_time.ToInternalValue());
  specifics.set_icon_url(icon_url);
  sync_pb::MetaInfo* meta_1 = specifics.add_meta_info();
  meta_1->set_key("key1");
  meta_1->set_value("value1");
  sync_pb::MetaInfo* meta_2 = specifics.add_meta_info();
  meta_2->set_key("key2");
  meta_2->set_value("value2");

  base::DictValue value = BookmarkSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.empty());
  const std::string* encoded_time = value.FindString("creation_time_us");
  EXPECT_TRUE(encoded_time);
  EXPECT_EQ(base::NumberToString(creation_time.ToInternalValue()),
            *encoded_time);
  const std::string* encoded_icon_url = value.FindString("icon_url");
  EXPECT_TRUE(encoded_icon_url);
  EXPECT_EQ(icon_url, *encoded_icon_url);

  const base::ListValue* meta_info_list = value.FindList("meta_info");

  EXPECT_EQ(2u, meta_info_list->size());
  const auto& meta_info_value = (*meta_info_list)[0].GetDict();
  ASSERT_TRUE((*meta_info_list)[0].is_dict());
  EXPECT_STREQ("key1", meta_info_value.FindString("key")->c_str());
  EXPECT_STREQ("value1", meta_info_value.FindString("value")->c_str());
  const auto& meta_info_value_1 = (*meta_info_list)[1].GetDict();
  ASSERT_TRUE((*meta_info_list)[1].is_dict());
  EXPECT_STREQ("key2", meta_info_value_1.FindString("key")->c_str());
  EXPECT_STREQ("value2", meta_info_value_1.FindString("value")->c_str());
}

TEST(ProtoValueConversionsTest, UniquePositionToValue) {
  sync_pb::SyncEntity entity;
  entity.mutable_unique_position()->set_custom_compressed_v1("test");

  base::DictValue value =
      SyncEntityToValue(entity, {.include_specifics = false}).TakeDict();
  const std::string* unique_position = value.FindString("unique_position");
  EXPECT_TRUE(unique_position);

  std::string expected_unique_position =
      UniquePosition::FromProto(entity.unique_position()).ToDebugString();
  EXPECT_EQ(expected_unique_position, *unique_position);
}

TEST(ProtoValueConversionsTest, SyncEntityToValueIncludeSpecifics) {
  sync_pb::SyncEntity entity;
  entity.mutable_specifics();

  base::DictValue value =
      SyncEntityToValue(entity, {.include_specifics = true}).TakeDict();
  EXPECT_TRUE(value.FindDict("specifics"));

  value = SyncEntityToValue(entity, {.include_specifics = false}).TakeDict();
  EXPECT_FALSE(value.FindDict("specifics"));
}

namespace {
// Returns whether the given value has specifics under the entries in the given
// path.
bool ValueHasSpecifics(const base::DictValue& value, const std::string& path) {
  const base::ListValue* entities_list = value.FindListByDottedPath(path);
  if (!entities_list) {
    return false;
  }

  const base::Value& entry_dictionary_value = (*entities_list)[0];
  if (!entry_dictionary_value.is_dict()) {
    return false;
  }

  const base::DictValue& entry_dictionary = entry_dictionary_value.GetDict();
  return entry_dictionary.FindDict("specifics") != nullptr;
}

MATCHER(ValueHasNonEmptyGetUpdateTriggers, "") {
  const base::DictValue& value_dict = arg;

  const base::ListValue* entities_list =
      value_dict.FindListByDottedPath("get_updates.from_progress_marker");
  if (!entities_list) {
    *result_listener << "no from_progress_marker list";
    return false;
  }

  const base::Value& entry_dictionary_value = entities_list->front();
  if (!entry_dictionary_value.is_dict()) {
    *result_listener << "from_progress_marker does not contain a dictionary";
    return false;
  }

  const base::DictValue& entry_dictionary = entry_dictionary_value.GetDict();
  const base::DictValue* get_update_triggers_dictionary =
      entry_dictionary.FindDict("get_update_triggers");
  if (!get_update_triggers_dictionary) {
    *result_listener << "no get_update_triggers dictionary";
    return false;
  }

  return !get_update_triggers_dictionary->empty();
}
}  // namespace

// Create a ClientToServerMessage with an EntitySpecifics.  Converting it to
// a value should respect the `include_specifics` flag.
TEST(ProtoValueConversionsTest, ClientToServerMessageToValue) {
  sync_pb::ClientToServerMessage message;
  sync_pb::CommitMessage* commit_message = message.mutable_commit();
  sync_pb::SyncEntity* entity = commit_message->add_entries();
  entity->mutable_specifics();

  base::DictValue value_with_specifics =
      ClientToServerMessageToValue(message, {.include_specifics = true})
          .TakeDict();
  EXPECT_FALSE(value_with_specifics.empty());
  EXPECT_TRUE(ValueHasSpecifics(value_with_specifics, "commit.entries"));

  base::DictValue value_without_specifics =
      ClientToServerMessageToValue(message, {.include_specifics = false})
          .TakeDict();
  EXPECT_FALSE(value_without_specifics.empty());
  EXPECT_FALSE(ValueHasSpecifics(value_without_specifics, "commit.entries"));
}

TEST(ProtoValueConversionsTest, ClientToServerMessageToValueGUTriggers) {
  sync_pb::ClientToServerMessage message;
  sync_pb::GetUpdateTriggers* get_update_triggers =
      message.mutable_get_updates()
          ->add_from_progress_marker()
          ->mutable_get_update_triggers();
  get_update_triggers->set_client_dropped_hints(false);
  get_update_triggers->set_server_dropped_hints(false);
  get_update_triggers->set_datatype_refresh_nudges(0);
  get_update_triggers->set_local_modification_nudges(0);
  get_update_triggers->set_initial_sync_in_progress(false);
  get_update_triggers->set_sync_for_resolve_conflict_in_progress(false);

  base::DictValue value_with_full_gu_triggers =
      ClientToServerMessageToValue(message,
                                   {.include_full_get_update_triggers = true})
          .TakeDict();
  EXPECT_FALSE(value_with_full_gu_triggers.empty());
  EXPECT_THAT(value_with_full_gu_triggers, ValueHasNonEmptyGetUpdateTriggers());

  base::DictValue value_without_full_gu_triggers =
      ClientToServerMessageToValue(message,
                                   {.include_full_get_update_triggers = false})
          .TakeDict();
  EXPECT_FALSE(value_without_full_gu_triggers.empty());
  EXPECT_THAT(value_without_full_gu_triggers,
              Not(ValueHasNonEmptyGetUpdateTriggers()));
}

// Create a ClientToServerResponse with an EntitySpecifics.  Converting it to
// a value should respect the `include_specifics` flag.
TEST(ProtoValueConversionsTest, ClientToServerResponseToValue) {
  sync_pb::ClientToServerResponse message;
  sync_pb::GetUpdatesResponse* response = message.mutable_get_updates();
  sync_pb::SyncEntity* entity = response->add_entries();
  entity->mutable_specifics();

  base::DictValue value_with_specifics =
      ClientToServerResponseToValue(message, {.include_specifics = true})
          .TakeDict();
  EXPECT_FALSE(value_with_specifics.empty());
  EXPECT_TRUE(ValueHasSpecifics(value_with_specifics, "get_updates.entries"));

  base::DictValue value_without_specifics =
      ClientToServerResponseToValue(message, {.include_specifics = false})
          .TakeDict();
  EXPECT_FALSE(value_without_specifics.empty());
  EXPECT_FALSE(
      ValueHasSpecifics(value_without_specifics, "get_updates.entries"));
}

TEST(ProtoValueConversionsTest, CompareSpecificsData) {
  sync_pb::ProductComparisonSpecifics specifics;
  specifics.set_uuid("my_uuid");
  specifics.set_creation_time_unix_epoch_millis(1708532099);
  specifics.set_update_time_unix_epoch_millis(1708642103);
  specifics.set_name("my_name");
  specifics.add_data();
  specifics.mutable_data(0)->set_url("https://www.foo.com");
  specifics.add_data();
  specifics.mutable_data(1)->set_url("https://www.bar.com");

  base::DictValue value =
      ProductComparisonSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.empty());

  EXPECT_THAT(value.FindString("uuid"), Pointee(Eq("my_uuid")));
  EXPECT_THAT(value.FindString("creation_time_unix_epoch_millis"),
              Pointee(Eq("1708532099")));
  EXPECT_THAT(value.FindString("update_time_unix_epoch_millis"),
              Pointee(Eq("1708642103")));
  EXPECT_THAT(value.FindString("name"), Pointee(Eq("my_name")));

  const base::ListValue* data_list = value.FindList("data");
  ASSERT_TRUE(data_list);
  EXPECT_EQ(2u, data_list->size());

  EXPECT_THAT((*data_list)[0].GetDict().FindString("url"),
              Pointee(Eq("https://www.foo.com")));
  EXPECT_THAT((*data_list)[1].GetDict().FindString("url"),
              Pointee(Eq("https://www.bar.com")));
}

TEST(ProtoValueConversionsTest, GeminiThreadSpecificsToValue) {
  sync_pb::GeminiThreadSpecifics gemini_specifics;
  gemini_specifics.set_conversation_id("my_id");
  gemini_specifics.set_title("my_title");
  gemini_specifics.set_last_turn_time_unix_epoch_millis(1770989828);

  base::DictValue value =
      GeminiThreadSpecificsToValue(gemini_specifics).TakeDict();
  EXPECT_FALSE(value.empty());
  EXPECT_THAT(value.FindString("conversation_id"), Pointee(Eq("my_id")));
  EXPECT_THAT(value.FindString("title"), Pointee(Eq("my_title")));
  EXPECT_THAT(value.FindString("last_turn_time_unix_epoch_millis"),
              Pointee(Eq("1770989828")));
}

TEST(ProtoValueConversionsTest, ThemeAndroidSpecificsToValue) {
  sync_pb::ThemeAndroidSpecifics specifics;
  specifics.set_use_custom_theme(true);

  // Populate `ChromeColorInfo`.
  auto* chrome_color_info = specifics.mutable_chrome_color_info();
  chrome_color_info->set_theme_color_id(12);
  chrome_color_info->set_last_daily_update_timestamp_unix_epoch_millis(
      1770989828);

  // Populate `NtpCustomBackground`.
  auto* ntp_background = specifics.mutable_ntp_background();
  ntp_background->set_url("https://example.com/img.png");
  ntp_background->set_main_color(12345);
  ntp_background->set_collection_id("collection_id");

  base::DictValue value = ThemeAndroidSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.empty());

  EXPECT_THAT(value.FindBool("use_custom_theme"), testing::Optional(true));

  const base::DictValue* color_info_dict = value.FindDict("chrome_color_info");
  ASSERT_TRUE(color_info_dict);
  EXPECT_THAT(color_info_dict->FindString("theme_color_id"), Pointee(Eq("12")));
  EXPECT_THAT(color_info_dict->FindString(
                  "last_daily_update_timestamp_unix_epoch_millis"),
              Pointee(Eq("1770989828")));

  const base::DictValue* bg_dict = value.FindDict("ntp_background");
  ASSERT_TRUE(bg_dict);
  EXPECT_THAT(bg_dict->FindString("url"),
              Pointee(Eq("https://example.com/img.png")));
  EXPECT_THAT(bg_dict->FindString("main_color"), Pointee(Eq("12345")));
}

TEST(ProtoValueConversionsTest, ThemeIosSpecificsToValue) {
  sync_pb::ThemeIosSpecifics specifics;

  // Populate `UserColorTheme`.
  auto* color_theme = specifics.mutable_user_color_theme();
  color_theme->set_color(4278190080);
  color_theme->set_browser_color_variant(sync_pb::UserColorTheme::TONAL_SPOT);

  // Populate `NtpCustomBackground`.
  auto* background = specifics.mutable_ntp_background();
  background->set_url("https://example.com/image.png");
  background->set_attribution_line_1("Photographer Name");
  background->set_collection_id("nature_collection");
  background->set_main_color(4278190080);

  base::DictValue value = ThemeIosSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.empty());

  const base::DictValue* color_dict = value.FindDict("user_color_theme");
  ASSERT_TRUE(color_dict);
  EXPECT_THAT(color_dict->FindString("color"), Pointee(Eq("4278190080")));
  EXPECT_THAT(color_dict->FindString("browser_color_variant"),
              Pointee(Eq("TONAL_SPOT")));

  const base::DictValue* bg_dict = value.FindDict("ntp_background");
  ASSERT_TRUE(bg_dict);
  EXPECT_THAT(bg_dict->FindString("url"),
              Pointee(Eq("https://example.com/image.png")));
  EXPECT_THAT(bg_dict->FindString("attribution_line_1"),
              Pointee(Eq("Photographer Name")));
  EXPECT_THAT(bg_dict->FindString("collection_id"),
              Pointee(Eq("nature_collection")));
  EXPECT_THAT(bg_dict->FindString("main_color"), Pointee(Eq("4278190080")));
}

TEST(ProtoValueConversionsTest, SendTabToSelfSpecificsToValue) {
  sync_pb::SendTabToSelfSpecifics specifics;
  specifics.set_guid("guid");
  specifics.set_url("https://foo.com");
  specifics.set_title("foo");
  specifics.set_shared_time_usec(12345);
  specifics.set_current_navigation_index(0);
  sync_pb::TabNavigation* navigation = specifics.add_navigation();
  navigation->set_virtual_url("https://foo.com");
  navigation->set_title("foo");

  base::DictValue value = SendTabToSelfSpecificsToValue(specifics).TakeDict();
  EXPECT_FALSE(value.empty());
  EXPECT_THAT(value.FindString("guid"), Pointee(Eq("guid")));
  EXPECT_THAT(value.FindString("url"), Pointee(Eq("https://foo.com")));
  EXPECT_THAT(value.FindString("title"), Pointee(Eq("foo")));
  EXPECT_THAT(value.FindString("shared_time_usec"), Pointee(Eq("12345")));
  EXPECT_THAT(value.FindString("current_navigation_index"), Pointee(Eq("0")));
  const base::ListValue* navigation_list = value.FindList("navigation");
  ASSERT_TRUE(navigation_list);
  EXPECT_EQ(1u, navigation_list->size());
  EXPECT_THAT((*navigation_list)[0].GetDict().FindString("virtual_url"),
              Pointee(Eq("https://foo.com")));
  EXPECT_THAT((*navigation_list)[0].GetDict().FindString("title"),
              Pointee(Eq("foo")));
}

TEST(ProtoValueConversionsTest,
     DeviceInfoSpecificsToValueRedactsSharingAuthSecret) {
  const std::string fcm_token = "test_fcm_token";
  const std::string p256dh_key = "test_p256dh_public_key";
  const std::string auth_secret(16, 's');

  sync_pb::DeviceInfoSpecifics specifics;
  sync_pb::SharingSpecificFields* sharing_fields =
      specifics.mutable_sharing_fields();
  sharing_fields->set_sender_id_fcm_token_v2(fcm_token);
  sharing_fields->set_sender_id_p256dh_v2(p256dh_key);
  sharing_fields->set_sender_id_auth_secret_v2(auth_secret);

  base::DictValue value = DeviceInfoSpecificsToValue(specifics).TakeDict();
  const base::DictValue* sharing_dict = value.FindDict("sharing_fields");
  ASSERT_TRUE(sharing_dict);
  EXPECT_THAT(sharing_dict->FindString("sender_id_fcm_token_v2"),
              Pointee(Eq(fcm_token)));
  EXPECT_THAT(sharing_dict->FindString("sender_id_p256dh_v2"),
              Pointee(Eq(base::Base64Encode(p256dh_key))));
  EXPECT_THAT(sharing_dict->FindString("sender_id_auth_secret_v2"),
              Pointee(Eq("<16-byte secret>")));
}

TEST(ProtoValueConversionsTest, DeviceInfoSpecificsToValueRedactsPaaskSecret) {
  const std::string peer_public_key = "test_peer_public_key";
  const std::string secret(32, 'k');

  sync_pb::DeviceInfoSpecifics specifics;
  sync_pb::PhoneAsASecurityKeySpecificFields* paask_fields =
      specifics.mutable_paask_fields();
  paask_fields->set_peer_public_key_x962(peer_public_key);
  paask_fields->set_secret(secret);

  base::DictValue value = DeviceInfoSpecificsToValue(specifics).TakeDict();
  const base::DictValue* paask_dict = value.FindDict("paask_fields");
  ASSERT_TRUE(paask_dict);
  EXPECT_THAT(paask_dict->FindStr("peer_public_key_x962"),
              Optional(Eq(base::Base64Encode(peer_public_key))));
  EXPECT_THAT(paask_dict->FindStr("secret"), Optional(Eq("<32-byte secret>")));
}

TEST(ProtoValueConversionsTest,
     WifiConfigurationSpecificsToValueRedactsPassphrase) {
  const std::string hex_ssid = "6E6574776F726B";
  const std::string passphrase = "super_secret_wifi_password";

  sync_pb::WifiConfigurationSpecifics specifics;
  specifics.set_hex_ssid(hex_ssid);
  specifics.set_passphrase(passphrase);

  base::DictValue value =
      WifiConfigurationSpecificsToValue(specifics).TakeDict();
  EXPECT_THAT(value.FindStr("hex_ssid"),
              Optional(Eq(base::Base64Encode(hex_ssid))));
  EXPECT_THAT(value.FindStr("passphrase"), Optional(Eq("<26-byte secret>")));
}

TEST(ProtoValueConversionsTest, CookieSpecificsToValueRedactsValue) {
  sync_pb::CookieSpecifics specifics;
  specifics.set_name("session_id");
  specifics.set_value("secret_cookie_token");
  specifics.set_domain("example.com");

  base::DictValue value = CookieSpecificsToValue(specifics).TakeDict();
  EXPECT_THAT(value.FindStr("name"), Optional(Eq("session_id")));
  EXPECT_THAT(value.FindStr("domain"), Optional(Eq("example.com")));
  EXPECT_THAT(value.FindStr("value"), Optional(Eq("<19-byte secret>")));
}

TEST(ProtoValueConversionsTest,
     PasswordSpecificsDataToValueRedactsPasswordAndNotes) {
  sync_pb::PasswordSpecificsData specifics;
  specifics.set_username_value("alice");
  specifics.set_password_value("hunter2");
  sync_pb::PasswordSpecificsData_Notes_Note* note =
      specifics.mutable_notes()->add_note();
  note->set_unique_display_name("recovery");
  note->set_value("my secret note");

  base::DictValue value = PasswordSpecificsDataToValue(specifics).TakeDict();
  EXPECT_THAT(value.FindStr("username_value"), Optional(Eq("alice")));
  EXPECT_THAT(value.FindStr("password_value"), Optional(Eq("<7-byte secret>")));

  const base::ListValue* notes_list = value.FindListByDottedPath("notes.note");
  ASSERT_TRUE(notes_list);
  ASSERT_EQ(1u, notes_list->size());
  const base::DictValue& note_dict = (*notes_list)[0].GetDict();
  EXPECT_THAT(note_dict.FindStr("unique_display_name"),
              Optional(Eq("recovery")));
  EXPECT_THAT(note_dict.FindStr("value"), Optional(Eq("<14-byte secret>")));
}

TEST(ProtoValueConversionsTest,
     PasswordSharingInvitationSpecificsToValueRedactsPassword) {
  sync_pb::OutgoingPasswordSharingInvitationSpecifics specifics;
  specifics.set_guid("invitation-guid");
  sync_pb::PasswordSharingInvitationData::PasswordGroupData* group_data =
      specifics.mutable_client_only_unencrypted_data()
          ->mutable_password_group_data();
  group_data->set_username_value("bob");
  group_data->set_password_value("shared_secret");

  base::DictValue value =
      OutgoingPasswordSharingInvitationSpecificsToValue(specifics).TakeDict();
  EXPECT_THAT(value.FindStr("guid"), Optional(Eq("invitation-guid")));
  const base::DictValue* group_dict = value.FindDictByDottedPath(
      "client_only_unencrypted_data.password_group_data");
  ASSERT_TRUE(group_dict);
  EXPECT_THAT(group_dict->FindStr("username_value"), Optional(Eq("bob")));
  EXPECT_THAT(group_dict->FindStr("password_value"),
              Optional(Eq("<13-byte secret>")));
}

}  // namespace
}  // namespace syncer
