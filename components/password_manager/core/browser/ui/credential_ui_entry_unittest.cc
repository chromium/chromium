// Copyright 2022 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "components/password_manager/core/browser/ui/credential_ui_entry.h"

#include <array>
#include <initializer_list>
#include <optional>
#include <vector>

#include "base/containers/to_vector.h"
#include "base/strings/utf_string_conversions.h"
#include "base/test/scoped_feature_list.h"
#include "base/time/time.h"
#include "components/password_manager/core/browser/features/password_features.h"
#include "components/password_manager/core/browser/passkey_credential.h"
#include "components/password_manager/core/browser/password_form.h"
#include "components/password_manager/core/browser/password_store/stored_credential.h"
#include "testing/gmock/include/gmock/gmock.h"
#include "testing/gtest/include/gtest/gtest.h"
#include "url/gurl.h"

namespace password_manager {

namespace {

using testing::ElementsAre;
using testing::UnorderedElementsAre;

constexpr char kTestCom[] = "https://test.com";
constexpr char kTestComChangePassword[] =
    "https://test.com/.well-known/change-password";
constexpr char kAndroidSignonRealm[] =
    "android://certificate_hash@com.test.client/";

// Creates matcher for a given domain info
auto ExpectDomain(const std::string& name, const GURL& url) {
  return AllOf(testing::Field(&CredentialUIEntry::DomainInfo::name, name),
               testing::Field(&CredentialUIEntry::DomainInfo::url, url));
}

// Creates a CredentialUIEntry with the given insecurity issue.
CredentialUIEntry CreateInsecureCredential(InsecureType insecure_type) {
  base::flat_map<InsecureType, InsecurityMetadata> form_issues;
  form_issues[insecure_type] = InsecurityMetadata();

  PasswordForm form;
  form.password_issues = form_issues;

  return CredentialUIEntry(form);
}

// Timestamps used to construct test `StoredCredential` entries.
struct CredentialTimestamps {
  base::Time date_created;
  base::Time date_last_used;
};

// Creates `StoredCredential` entries populated with the timestamps from
// `entries`.
std::vector<StoredCredential> CreateStoredCredentials(
    std::initializer_list<CredentialTimestamps> entries) {
  return base::ToVector(entries, [](const CredentialTimestamps& entry) {
    StoredCredential credential;
    credential.date_created = entry.date_created;
    credential.date_last_used = entry.date_last_used;
    return credential;
  });
}

}  // namespace

TEST(CredentialUIEntryTest, CredentialUIEntryFromFormRecoveryFlagOn) {
  const std::u16string kUsername = u"testUsername00";
  const std::u16string kPassword = u"testPassword01";
  const std::u16string kBackupPassword = u"backupPassword";

  PasswordForm form;
  form.app_display_name = "g.com";
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.blocked_by_user = false;
  form.username_value = kUsername;
  form.password_value = PasswordString(std::u16string(kPassword));
  form.in_store = PasswordForm::Store::kProfileStore;
  form.SetPasswordBackupNote(kBackupPassword);
  auto backup_creation_timestamp = form.GetPasswordBackupDateCreated();

  CredentialUIEntry entry = CredentialUIEntry(form);

  unsigned long size = 1;
  EXPECT_FALSE(entry.IsPasskey());
  EXPECT_FALSE(entry.passkey_info.has_value());
  EXPECT_EQ(entry.facets.size(), size);
  EXPECT_EQ(entry.facets[0].signon_realm, "https://g.com/");
  EXPECT_EQ(entry.stored_in.size(), size);
  EXPECT_EQ(entry.username, kUsername);
  EXPECT_EQ(entry.password, kPassword);
  EXPECT_EQ(entry.backup_password->value, kBackupPassword);
  EXPECT_EQ(entry.backup_password->creation_timestamp,
            backup_creation_timestamp);
  EXPECT_EQ(entry.blocked_by_user, false);
}

TEST(CredentialUIEntryTest,
     CredentialUIEntryFromFormsVectorWithIdenticalNotesRecoveryFlagOn) {
  std::vector<PasswordForm> forms;
  const std::u16string kUsername = u"testUsername00";
  const std::u16string kPassword = u"testPassword01";
  const std::u16string kBackupPassword = u"backupPassword";
  const std::u16string kNote = u"Test New Note \n";

  PasswordForm form;
  form.app_display_name = "g.com";
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.blocked_by_user = false;
  form.username_value = kUsername;
  form.password_value = PasswordString(std::u16string(kPassword));
  form.SetNoteWithEmptyUniqueDisplayName(kNote);
  form.in_store = PasswordForm::Store::kProfileStore;
  forms.push_back(std::move(form));

  PasswordForm form2;
  form2.app_display_name = "g2.com";
  form2.signon_realm = "https://g2.com/";
  form2.url = GURL(form2.signon_realm);
  form2.blocked_by_user = false;
  form2.username_value = kUsername;
  form2.password_value = PasswordString(std::u16string(kPassword));
  form2.SetNoteWithEmptyUniqueDisplayName(kNote);
  form2.in_store = PasswordForm::Store::kAccountStore;
  form2.SetPasswordBackupNote(kBackupPassword);
  auto backup_creation_timestamp = form2.GetPasswordBackupDateCreated();
  forms.push_back(std::move(form2));

  PasswordForm form3;
  form3.app_display_name = "g3.com";
  form3.signon_realm = "https://g3.com/";
  form3.url = GURL(form3.signon_realm);
  form3.blocked_by_user = false;
  form3.username_value = kUsername;
  form3.password_value = PasswordString(std::u16string(kPassword));
  form3.in_store = PasswordForm::Store::kAccountStore;
  forms.push_back(std::move(form3));

  CredentialUIEntry entry = CredentialUIEntry(forms);

  EXPECT_EQ(entry.facets.size(), forms.size());
  EXPECT_EQ(entry.facets[0].signon_realm, "https://g.com/");
  EXPECT_EQ(entry.facets[1].signon_realm, "https://g2.com/");
  EXPECT_EQ(entry.facets[2].signon_realm, "https://g3.com/");
  unsigned long stored_in_size = 2;
  EXPECT_EQ(entry.stored_in.size(), stored_in_size);
  EXPECT_EQ(entry.username, kUsername);
  EXPECT_EQ(entry.password, kPassword);
  EXPECT_EQ(entry.backup_password->value, kBackupPassword);
  EXPECT_EQ(entry.backup_password->creation_timestamp,
            backup_creation_timestamp);
  EXPECT_EQ(entry.note, kNote);
  EXPECT_EQ(entry.blocked_by_user, false);
}

TEST(CredentialUIEntryTest, CredentialUIEntryFromPasskey) {
  const std::vector<uint8_t> cred_id = {1, 2, 3, 4};
  const std::vector<uint8_t> user_id = {5, 6, 7, 4};
  constexpr char16_t kUsername[] = u"marisa";
  constexpr char16_t kDisplayName[] = u"Marisa Kirisame";
  constexpr char kRpId[] = "rpid.com";
  PasskeyCredential passkey(
      PasskeyCredential::Source::kAndroidPhone, PasskeyCredential::RpId(kRpId),
      PasskeyCredential::CredentialId(cred_id),
      PasskeyCredential::UserId(user_id),
      PasskeyCredential::Username(base::UTF16ToUTF8(kUsername)),
      PasskeyCredential::DisplayName(base::UTF16ToUTF8(kDisplayName)),
      /*creation_time=*/std::nullopt,
      /*last_used_time=*/std::nullopt,
      /*hidden=*/true);
  CredentialUIEntry entry(passkey);
  EXPECT_TRUE(entry.IsPasskey());
  ASSERT_TRUE(entry.passkey_info.has_value());
  EXPECT_EQ(entry.passkey_info->credential_id, cred_id);
  EXPECT_EQ(entry.username, kUsername);
  EXPECT_EQ(entry.passkey_info->user_display_name, kDisplayName);
  EXPECT_TRUE(entry.passkey_info->hidden);
  EXPECT_EQ(entry.passkey_info->rp_id, kRpId);
  ASSERT_EQ(entry.facets.size(), 1u);
  EXPECT_EQ(entry.facets.at(0).url, GURL("https://rpid.com/"));
  EXPECT_EQ(entry.facets.at(0).signon_realm, "https://rpid.com");
  EXPECT_TRUE(entry.stored_in.empty());
  EXPECT_EQ(entry.creation_time, std::nullopt);
  EXPECT_TRUE(entry.last_used_time.is_null());
}

// Tests that passkey `creation_time` and `last_used_time` propagate into
// `CredentialUIEntry`, leaving `last_used_time` null when unset rather than
// falling back to `creation_time`.
TEST(CredentialUIEntryTest, CredentialUIEntryFromPasskeyTimestamps) {
  const base::Time creation_time = base::Time::FromTimeT(100);
  const base::Time last_used_time = base::Time::FromTimeT(200);
  auto make_passkey = [creation_time](std::optional<base::Time> last_used) {
    return PasskeyCredential(PasskeyCredential::Source::kAndroidPhone,
                             PasskeyCredential::RpId("rpid.com"),
                             PasskeyCredential::CredentialId({1, 2, 3, 4}),
                             PasskeyCredential::UserId({5, 6, 7, 4}),
                             PasskeyCredential::Username("marisa"),
                             PasskeyCredential::DisplayName("Marisa Kirisame"),
                             creation_time, last_used);
  };

  CredentialUIEntry entry_with_last_used(make_passkey(last_used_time));
  EXPECT_EQ(entry_with_last_used.creation_time, creation_time);
  EXPECT_EQ(entry_with_last_used.last_used_time, last_used_time);

  CredentialUIEntry entry_without_last_used(make_passkey(std::nullopt));
  EXPECT_EQ(entry_without_last_used.creation_time, creation_time);
  EXPECT_TRUE(entry_without_last_used.last_used_time.is_null());
}

TEST(CredentialUIEntryTest, TestGetAffiliatedDomains) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;
  android_form.app_display_name = "g3.com";
  android_form.affiliated_web_realm = kTestCom;

  PasswordForm web_form;
  web_form.signon_realm = "https://g.com/";
  web_form.url = GURL(web_form.signon_realm);

  CredentialUIEntry entry = CredentialUIEntry({android_form, web_form});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              UnorderedElementsAre(
                  ExpectDomain(android_form.app_display_name,
                               GURL(android_form.affiliated_web_realm)),
                  ExpectDomain("g.com", web_form.url)));
}

TEST(CredentialUIEntryTest, TestGetAffiliatedDomainsHttpForm) {
  PasswordForm form;
  form.signon_realm = "http://g.com/";
  form.url = GURL(form.signon_realm);

  CredentialUIEntry entry = CredentialUIEntry({form});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              ElementsAre(ExpectDomain("http://g.com", GURL(form.url))));
}

TEST(CredentialUIEntryTest, TestGetAffiliatedDomainsEmptyAndroidForm) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;

  CredentialUIEntry entry = CredentialUIEntry({android_form});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              ElementsAre(ExpectDomain(
                  "client.test.com", GURL("https://play.google.com/store/apps/"
                                          "details?id=com.test.client"))));
}

TEST(CredentialUIEntryTest,
     CredentialUIEntryFromFormsVectorWithDifferentNotes) {
  std::vector<PasswordForm> forms;
  const auto kNotes =
      std::to_array<std::u16string>({u"Note", u"", u"Another note"});

  for (const auto& kNote : kNotes) {
    PasswordForm form;
    form.signon_realm = "https://g.com/";
    form.url = GURL(form.signon_realm);
    form.password_value = PasswordString(u"pwd");
    form.SetNoteWithEmptyUniqueDisplayName(kNote);
    forms.push_back(std::move(form));
  }

  CredentialUIEntry entry = CredentialUIEntry(forms);

  // Notes are concatenated alphabetically.
  EXPECT_EQ(entry.note, kNotes[2] + u"\n" + kNotes[0]);
}

TEST(CredentialUIEntryTest, CredentialUIEntryInsecureHelpers) {
  PasswordForm form;
  auto entry = CredentialUIEntry(form);

  EXPECT_FALSE(entry.IsLeaked());
  EXPECT_FALSE(entry.IsPhished());
  EXPECT_FALSE(entry.IsWeak());
  EXPECT_FALSE(entry.IsReused());

  auto leaked_entry = CreateInsecureCredential(InsecureType::kLeaked);
  EXPECT_TRUE(leaked_entry.IsLeaked());
  EXPECT_TRUE(IsCompromised(leaked_entry));

  auto phished_entry = CreateInsecureCredential(InsecureType::kPhished);
  EXPECT_TRUE(phished_entry.IsPhished());
  EXPECT_TRUE(IsCompromised(phished_entry));

  auto weak_entry = CreateInsecureCredential(InsecureType::kWeak);
  EXPECT_TRUE(weak_entry.IsWeak());

  auto reused_entry = CreateInsecureCredential(InsecureType::kReused);
  EXPECT_TRUE(reused_entry.IsReused());
}

TEST(CredentialUIEntryTest, TestGetAffiliatedDomainsWithDuplicates) {
  PasswordForm form1;
  form1.signon_realm = "https://g.com/";
  form1.url = GURL("https://g.com/");

  PasswordForm form2;
  form2.signon_realm = "https://g.com/";
  form2.url = GURL("https://g.com/");

  CredentialUIEntry entry = CredentialUIEntry({form1, form2});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              ElementsAre(ExpectDomain("g.com", form1.url)));
}

TEST(CredentialUIEntryTest, TestGetAffiliatedDuplicatesWithDifferentUrls) {
  PasswordForm form1;
  form1.signon_realm = "https://g.com/";
  form1.url = GURL("https://g.com/login/");

  PasswordForm form2;
  form2.signon_realm = "https://g.com/";
  form2.url = GURL("https://g.com/sign%20in/");

  CredentialUIEntry entry = CredentialUIEntry({form1, form2});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              UnorderedElementsAre(ExpectDomain("g.com", form1.url),
                                   ExpectDomain("g.com", form2.url)));
}

TEST(CredentialUIEntryTest, TestGetInvalidAffiliatedDomains) {
  PasswordForm form;
  form.signon_realm = "htt://g.com/";
  form.url = GURL("htt://g.com/login/");

  CredentialUIEntry entry = CredentialUIEntry({form});
  EXPECT_THAT(entry.GetAffiliatedDomains(),
              ElementsAre(ExpectDomain("htt://g.com/login/", form.url)));
}

TEST(CredentialUIEntryTest, TestGetChangeURLAndroid) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;
  android_form.affiliated_web_realm = kTestCom;
  CredentialUIEntry entry = CredentialUIEntry(android_form);
  EXPECT_EQ(entry.GetChangePasswordURL(), GURL(kTestComChangePassword));
}

TEST(CredentialUIEntryTest, TestGetChangeURLAndroidNoAffiliatedWebRealm) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;
  CredentialUIEntry entry = CredentialUIEntry(android_form);
  EXPECT_FALSE(entry.GetChangePasswordURL());
}

TEST(CredentialUIEntryTest, TestGetChangeURLWebForm) {
  PasswordForm web_form;
  web_form.url = GURL(kTestCom);
  CredentialUIEntry entry = CredentialUIEntry(web_form);
  EXPECT_EQ(entry.GetChangePasswordURL(), GURL(kTestComChangePassword));
}

TEST(CredentialUIEntryTest, TestGetChangeURLWebFormHttp) {
  PasswordForm web_form;
  web_form.url = GURL("http://test.com/login");
  CredentialUIEntry entry = CredentialUIEntry(web_form);
  EXPECT_EQ(entry.GetChangePasswordURL(),
            GURL("http://test.com/.well-known/change-password"));
}

TEST(CredentialUIEntryTest, TestGetChangeURLWebFormNonHttpScheme) {
  PasswordForm web_form;
  web_form.url = GURL("chrome://flags/");
  CredentialUIEntry entry = CredentialUIEntry(web_form);
  EXPECT_EQ(entry.GetChangePasswordURL(), std::nullopt);
}

TEST(CredentialUIEntryTest, TestGetChangeURLAndroidNonHttpAffiliatedWebRealm) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;
  android_form.affiliated_web_realm = "chrome://flags/";
  CredentialUIEntry entry = CredentialUIEntry(android_form);
  EXPECT_EQ(entry.GetChangePasswordURL(), std::nullopt);
}

TEST(CredentialUIEntryTest, TestGetChangeURLAndroidInvalidAffiliatedWebRealm) {
  PasswordForm android_form;
  android_form.signon_realm = kAndroidSignonRealm;
  android_form.affiliated_web_realm = "invalid";
  CredentialUIEntry entry = CredentialUIEntry(android_form);
  EXPECT_EQ(entry.GetChangePasswordURL(), std::nullopt);
}

TEST(CredentialUIEntryTest, EntriesDifferingByStoreShouldMapToSameKey) {
  PasswordForm account_form;
  account_form.signon_realm = "https://g.com/";
  account_form.url = GURL(account_form.signon_realm);
  account_form.blocked_by_user = false;
  account_form.in_store = PasswordForm::Store::kAccountStore;

  PasswordForm profile_form(account_form);
  profile_form.in_store = PasswordForm::Store::kProfileStore;

  EXPECT_EQ(CreateCredentialSortKey(CredentialUIEntry(account_form)),
            CreateCredentialSortKey(CredentialUIEntry(profile_form)));
}

TEST(CredentialUIEntryTest, PasswordIsComparedOutsideSortKey) {
  PasswordForm form;
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.username_value = u"user";
  form.password_value = PasswordString(std::u16string(u"password1"));

  CredentialUIEntry credential1(form);
  form.password_value = PasswordString(std::u16string(u"password2"));
  CredentialUIEntry credential2(form);

  EXPECT_EQ(CreateCredentialSortKey(credential1),
            CreateCredentialSortKey(credential2));
  EXPECT_NE(credential1, credential2);
  EXPECT_FALSE(AreCredentialsEquivalent(credential1, credential2));

  credential1.blocked_by_user = true;
  credential2.blocked_by_user = true;
  EXPECT_NE(credential1, credential2);
  EXPECT_TRUE(AreCredentialsEquivalent(credential1, credential2));
}

TEST(CredentialUIEntryTest, EqualityComparesAllFields) {
  PasswordForm form;
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.username_value = u"user";
  form.password_value = PasswordString(std::u16string(u"password"));
  form.in_store = PasswordForm::Store::kProfileStore;

  const CredentialUIEntry baseline(form);
  EXPECT_EQ(baseline, CredentialUIEntry(form));

  {
    CredentialUIEntry different_note = baseline;
    different_note.note = u"new note";
    EXPECT_NE(baseline, different_note);
  }
  {
    CredentialUIEntry different_store = baseline;
    different_store.stored_in = {PasswordForm::Store::kAccountStore};
    EXPECT_NE(baseline, different_store);
  }
  {
    CredentialUIEntry different_issues = baseline;
    different_issues.password_issues[InsecureType::kLeaked] =
        InsecurityMetadata();
    EXPECT_NE(baseline, different_issues);
  }
  {
    CredentialUIEntry different_backup = baseline;
    different_backup.backup_password = {
        .value = u"backup", .creation_timestamp = base::Time::FromTimeT(10)};
    EXPECT_NE(baseline, different_backup);
  }
  {
    CredentialUIEntry different_facet = baseline;
    different_facet.facets.push_back(baseline.facets[0]);
    different_facet.facets.back().signon_realm = "https://m.g.com/";
    EXPECT_NE(baseline, different_facet);
  }
  {
    CredentialUIEntry different_creation_time = baseline;
    different_creation_time.creation_time = base::Time::FromTimeT(100);
    EXPECT_NE(baseline, different_creation_time);
  }
  {
    CredentialUIEntry different_last_used_time = baseline;
    different_last_used_time.last_used_time = base::Time::FromTimeT(200);
    EXPECT_NE(baseline, different_last_used_time);
  }
  const CredentialUIEntry passkey_baseline(PasskeyCredential(
      PasskeyCredential::Source::kAndroidPhone,
      PasskeyCredential::RpId("g.com"),
      PasskeyCredential::CredentialId({1, 2, 3, 4}),
      PasskeyCredential::UserId(), PasskeyCredential::Username("user"),
      PasskeyCredential::DisplayName("Display Name")));
  EXPECT_NE(baseline, passkey_baseline);
  {
    CredentialUIEntry different_hidden = passkey_baseline;
    different_hidden.passkey_info->hidden = true;
    EXPECT_NE(passkey_baseline, different_hidden);
  }
  {
    CredentialUIEntry different_rp_id = passkey_baseline;
    different_rp_id.passkey_info->rp_id = "other.com";
    EXPECT_NE(passkey_baseline, different_rp_id);
  }
}

TEST(CredentialUIEntryTest, StructuredKeyAvoidsFieldBoundaryCollisions) {
  PasswordForm form;
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.username_value = u"user name";
  form.password_value = PasswordString(std::u16string(u"password"));
  CredentialUIEntry credential1(form);

  form.username_value = u"user";
  form.password_value = PasswordString(std::u16string(u"name password"));
  CredentialUIEntry credential2(form);

  EXPECT_NE(CreateCredentialSortKey(credential1),
            CreateCredentialSortKey(credential2));
  EXPECT_NE(credential1, credential2);
}

TEST(CredentialUIEntryTest, PasskeyVsPasswordSortKey) {
  PasswordForm form;
  form.signon_realm = "https://test.com/";
  form.url = GURL(form.signon_realm);
  form.username_value = u"victor";
  CredentialUIEntry password(std::move(form));

  PasskeyCredential passkey_credential(
      PasskeyCredential::Source::kAndroidPhone,
      PasskeyCredential::RpId("test.com"),
      PasskeyCredential::CredentialId({1, 2, 3, 4}),
      PasskeyCredential::UserId(), PasskeyCredential::Username("victor"));
  CredentialUIEntry passkey(std::move(passkey_credential));

  EXPECT_NE(CreateCredentialSortKey(password),
            CreateCredentialSortKey(passkey));
}

// Tests that two passkeys that are equal in everything but the display name
// have different sort keys.
TEST(CredentialUIEntryTest, PasskeyDifferentSortKeyForDifferentDisplayName) {
  PasskeyCredential passkey_credential(
      PasskeyCredential::Source::kAndroidPhone,
      PasskeyCredential::RpId("test.com"),
      PasskeyCredential::CredentialId({1, 2, 3, 4}),
      PasskeyCredential::UserId(), PasskeyCredential::Username("victor"),
      PasskeyCredential::DisplayName("Display Name 1"));
  CredentialUIEntry passkey1(std::move(passkey_credential));
  CredentialUIEntry passkey2 = passkey1;
  passkey2.passkey_info->user_display_name = u"Display Name 2";

  EXPECT_NE(CreateCredentialSortKey(passkey1),
            CreateCredentialSortKey(passkey2));
}

TEST(CredentialUIEntryTest, CredentialUIEntryFromStoredCredential) {
  const std::u16string kUsername = u"storedUsername";
  const std::u16string kPassword = u"storedPassword";
  const std::u16string kNote = u"storedNote";

  StoredCredential cred;
  cred.app_display_name = "example.com";
  cred.signon_realm = "https://example.com/";
  cred.url = GURL(cred.signon_realm);
  cred.username_value = kUsername;
  cred.password_value = PasswordString(std::u16string(kPassword));
  cred.SetPasswordNote(kNote);
  cred.in_store = PasswordForm::Store::kProfileStore;

  CredentialUIEntry entry(cred);

  EXPECT_EQ(CreateCredentialSortKey(cred), CreateCredentialSortKey(entry));
  EXPECT_EQ(entry.username, kUsername);
  EXPECT_EQ(entry.password, kPassword);
  EXPECT_EQ(entry.note, kNote);
  ASSERT_EQ(entry.facets.size(), 1u);
  EXPECT_EQ(entry.facets[0].signon_realm, "https://example.com/");
  EXPECT_TRUE(entry.stored_in.contains(PasswordForm::Store::kProfileStore));
}

// Tests that constructing a `CredentialUIEntry` from a single
// `StoredCredential` leaves `creation_time` as `std::nullopt` when
// `date_created` is null and populates it when `date_created` is non-null.
TEST(CredentialUIEntryTest, CredentialUIEntryFromStoredCredentialCreationTime) {
  StoredCredential credential_without_creation_time;
  CredentialUIEntry entry_without_creation_time(
      credential_without_creation_time);
  EXPECT_EQ(entry_without_creation_time.creation_time, std::nullopt);

  StoredCredential credential_with_creation_time;
  credential_with_creation_time.date_created = base::Time::FromTimeT(100);
  CredentialUIEntry entry_with_creation_time(credential_with_creation_time);
  EXPECT_EQ(entry_with_creation_time.creation_time, base::Time::FromTimeT(100));
}

TEST(CredentialUIEntryTest, CredentialUIEntryFromStoredCredentialsVector) {
  StoredCredential cred1;
  cred1.app_display_name = "example.com";
  cred1.signon_realm = "https://example.com/";
  cred1.url = GURL(cred1.signon_realm);
  cred1.username_value = u"user";
  cred1.password_value = PasswordString(std::u16string(u"pass"));
  cred1.in_store = PasswordForm::Store::kProfileStore;

  StoredCredential cred2;
  cred2.app_display_name = "example2.com";
  cred2.signon_realm = "https://example2.com/";
  cred2.url = GURL(cred2.signon_realm);
  cred2.username_value = u"user";
  cred2.password_value = PasswordString(std::u16string(u"pass"));
  cred2.in_store = PasswordForm::Store::kAccountStore;

  std::vector<StoredCredential> creds;
  creds.push_back(std::move(cred1));
  creds.push_back(std::move(cred2));

  CredentialUIEntry entry(creds);

  EXPECT_EQ(entry.facets.size(), 2u);
  EXPECT_EQ(entry.stored_in.size(), 2u);
  EXPECT_TRUE(entry.stored_in.contains(PasswordForm::Store::kProfileStore));
  EXPECT_TRUE(entry.stored_in.contains(PasswordForm::Store::kAccountStore));
}

TEST(CredentialUIEntryTest,
     CredentialUIEntryFromStoredCredentialsVectorDeduplicatesFacets) {
  StoredCredential profile_cred;
  profile_cred.app_display_name = "example.com";
  profile_cred.signon_realm = "https://example.com/";
  profile_cred.url = GURL(profile_cred.signon_realm);
  profile_cred.username_value = u"user";
  profile_cred.password_value = PasswordString(u"pass");
  profile_cred.in_store = PasswordForm::Store::kProfileStore;

  StoredCredential account_cred;
  account_cred.app_display_name = "example.com";
  account_cred.signon_realm = "https://example.com/";
  account_cred.url = GURL(account_cred.signon_realm);
  account_cred.username_value = u"user";
  account_cred.password_value = PasswordString(u"pass");
  account_cred.in_store = PasswordForm::Store::kAccountStore;

  std::vector<StoredCredential> creds;
  creds.push_back(std::move(profile_cred));
  creds.push_back(std::move(account_cred));

  CredentialUIEntry entry(creds);

  EXPECT_EQ(entry.facets.size(), 1u);
  EXPECT_EQ(entry.stored_in.size(), 2u);
  EXPECT_TRUE(entry.stored_in.contains(PasswordForm::Store::kProfileStore));
  EXPECT_TRUE(entry.stored_in.contains(PasswordForm::Store::kAccountStore));
}

// Tests that grouped `StoredCredential`s aggregate the earliest non-null
// `date_created` and most recent `date_last_used`.
TEST(CredentialUIEntryTest,
     CredentialUIEntryFromStoredCredentialsVectorAggregatesTimestamps) {
  const std::vector<StoredCredential> credentials = CreateStoredCredentials({
      {.date_created = base::Time(), .date_last_used = base::Time()},
      {.date_created = base::Time::FromTimeT(300),
       .date_last_used = base::Time::FromTimeT(200)},
      {.date_created = base::Time::FromTimeT(100),
       .date_last_used = base::Time()},
      {.date_created = base::Time(),
       .date_last_used = base::Time::FromTimeT(400)},
      {.date_created = base::Time::FromTimeT(200),
       .date_last_used = base::Time::FromTimeT(100)},
      {.date_created = base::Time(), .date_last_used = base::Time()},
  });

  CredentialUIEntry entry(credentials);
  EXPECT_EQ(entry.creation_time, base::Time::FromTimeT(100));
  EXPECT_EQ(entry.last_used_time, base::Time::FromTimeT(400));
}

// Tests that grouped `StoredCredential`s with all-null timestamps leave
// `creation_time` as `std::nullopt` and `last_used_time` null.
TEST(CredentialUIEntryTest,
     CredentialUIEntryFromStoredCredentialsVectorAllNullTimestamps) {
  const std::vector<StoredCredential> credentials = CreateStoredCredentials({
      {.date_created = base::Time(), .date_last_used = base::Time()},
      {.date_created = base::Time(), .date_last_used = base::Time()},
  });

  CredentialUIEntry entry(credentials);
  EXPECT_EQ(entry.creation_time, std::nullopt);
  EXPECT_TRUE(entry.last_used_time.is_null());
}

TEST(CredentialUIEntryTest, AreCredentialsEquivalent) {
  PasswordForm form;
  form.signon_realm = "https://g.com/";
  form.url = GURL(form.signon_realm);
  form.username_value = u"user";
  form.password_value = PasswordString(u"password");
  form.in_store = PasswordForm::Store::kProfileStore;

  CredentialUIEntry credential1(form);
  CredentialUIEntry credential2(form);
  credential2.note = u"updated note";
  credential2.stored_in = {PasswordForm::Store::kAccountStore};
  credential2.password_issues[InsecureType::kWeak] = InsecurityMetadata();
  EXPECT_TRUE(AreCredentialsEquivalent(credential1, credential2));

  {
    CredentialUIEntry different_username = credential1;
    different_username.username = u"other_user";
    EXPECT_FALSE(AreCredentialsEquivalent(credential1, different_username));
  }
  {
    CredentialUIEntry different_url = credential1;
    different_url.facets[0].signon_realm = "https://other.com/";
    different_url.facets[0].url = GURL("https://other.com/");
    EXPECT_FALSE(AreCredentialsEquivalent(credential1, different_url));
  }

  credential2.password = PasswordString(u"other_password");
  EXPECT_FALSE(AreCredentialsEquivalent(credential1, credential2));

  credential1.blocked_by_user = true;
  EXPECT_FALSE(AreCredentialsEquivalent(credential1, CredentialUIEntry(form)));

  credential2.blocked_by_user = true;
  EXPECT_TRUE(AreCredentialsEquivalent(credential1, credential2));

  PasskeyCredential passkey(PasskeyCredential::Source::kAndroidPhone,
                            PasskeyCredential::RpId("g.com"),
                            PasskeyCredential::CredentialId({1, 2, 3, 4}),
                            PasskeyCredential::UserId(),
                            PasskeyCredential::Username("user"),
                            PasskeyCredential::DisplayName("Display Name"));
  CredentialUIEntry passkey1(passkey);
  CredentialUIEntry passkey2(passkey);
  passkey2.passkey_info->hidden = true;
  passkey2.passkey_info->rp_id = "other.com";
  passkey2.creation_time = base::Time::FromTimeT(42);
  EXPECT_TRUE(AreCredentialsEquivalent(passkey1, passkey2));

  {
    CredentialUIEntry different_cred_id = passkey1;
    different_cred_id.passkey_info->credential_id = {5, 6, 7, 8};
    EXPECT_FALSE(AreCredentialsEquivalent(passkey1, different_cred_id));
  }
  {
    CredentialUIEntry different_display_name = passkey1;
    different_display_name.passkey_info->user_display_name = u"Other Name";
    EXPECT_FALSE(AreCredentialsEquivalent(passkey1, different_display_name));
  }
}

}  // namespace password_manager
