// Copyright 2024 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_OS_CRYPT_ASYNC_BROWSER_FREEDESKTOP_SECRET_KEY_PROVIDER_H_
#define COMPONENTS_OS_CRYPT_ASYNC_BROWSER_FREEDESKTOP_SECRET_KEY_PROVIDER_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/files/scoped_file.h"
#include "base/gtest_prod_util.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/ref_counted_memory.h"
#include "base/memory/weak_ptr.h"
#include "base/sequence_checker.h"
#include "base/time/time.h"
#include "build/branding_buildflags.h"
#include "components/dbus/utils/call_method.h"
#include "components/dbus/utils/check_for_service_and_start.h"
#include "components/dbus/utils/connect_to_signal.h"
#include "components/dbus/utils/name_has_owner.h"
#include "components/os_crypt/async/browser/key_provider.h"
#include "dbus/bus.h"
#include "dbus/object_path.h"
#include "dbus/object_proxy.h"

class PrefRegistrySimple;
class PrefService;

namespace os_crypt_async {

// FreedesktopSecretKeyProvider uses the org.freedesktop.secrets interface
// to retrieve a secret from backend (GNOME Keyring, KWallet, KeePassXC),
// which can then be used to encrypt confidential data. If registration with
// D-Bus services fails, this class will fallback to using PosixKeyProvider.
//
// After a successful run, the password store that provided the key is
// remembered in `local_state`. Unless a password store is specified
// explicitly, the remembered one is preferred over the desktop environment's
// default on later runs, so that switching desktops doesn't switch to a
// different secret. It is started even if it doesn't belong to the current
// desktop, so it may ask to be unlocked there, e.g. KWallet in a GNOME session.
// The desktop's default is only used instead if the remembered password store
// isn't available at all.
class FreedesktopSecretKeyProvider : public KeyProvider {
 public:
  // `local_state` may be null, in which case nothing is remembered.
  FreedesktopSecretKeyProvider(const std::string& password_store,
                               const std::string& product_name,
                               PrefService* local_state,
                               scoped_refptr<dbus::Bus> bus);
  ~FreedesktopSecretKeyProvider() override;

  static void RegisterLocalPrefs(PrefRegistrySimple* registry);

  // KeyProvider:
  void GetKey(KeyCallback callback) override;
  bool UseForEncryption() override;

 private:
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest, BasicHappyPath);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           CreateCollectionAndItemWithUnlockPrompt);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest, KWallet);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           KWalletCreateFolderAndPassword);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           SearchItemsWithItemUnlockPrompt);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           ReadAliasNoReplyIsTemporary);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           UnlockNoReplyIsTemporary);
  FRIEND_TEST_ALL_PREFIXES(FreedesktopSecretKeyProviderTest,
                           KWalletNoReplyIsTemporary);
  friend class FreedesktopSecretKeyProviderTest;
  friend class FreedesktopSecretKeyProviderCompatTest;

  template <typename T>
  class Prompter;

  // Timeout for replies to method calls. None of the methods called wait for
  // user input (unlocking happens through Prompt objects whose Completed
  // signal is waited for without a timeout, or through KWallet's openAsync), so
  // a backend that doesn't reply within this time is considered unresponsive.
  static constexpr base::TimeDelta kMethodCallTimeout = base::Seconds(3);

  static constexpr char kSecretServiceName[] = "org.freedesktop.secrets";
  static constexpr char kSecretServicePath[] = "/org/freedesktop/secrets";
  static constexpr char kSecretServiceInterface[] =
      "org.freedesktop.Secret.Service";
  static constexpr char kSecretCollectionInterface[] =
      "org.freedesktop.Secret.Collection";
  static constexpr char kSecretSessionInterface[] =
      "org.freedesktop.Secret.Session";
  static constexpr char kSecretPromptInterface[] =
      "org.freedesktop.Secret.Prompt";

  static constexpr char kMethodReadAlias[] = "ReadAlias";
  static constexpr char kMethodCreateCollection[] = "CreateCollection";
  static constexpr char kMethodGetSecrets[] = "GetSecrets";
  static constexpr char kMethodOpenSession[] = "OpenSession";
  static constexpr char kMethodCreateItem[] = "CreateItem";
  static constexpr char kMethodUnlock[] = "Unlock";
  static constexpr char kMethodClose[] = "Close";
  static constexpr char kMethodSearchItems[] = "SearchItems";
  static constexpr char kPropertiesInterface[] =
      "org.freedesktop.DBus.Properties";
  static constexpr char kMethodGet[] = "Get";
  static constexpr char kMethodPrompt[] = "Prompt";

  static constexpr char kKWalletInterface[] = "org.kde.KWallet";
  static constexpr char kKWalletMethodIsEnabled[] = "isEnabled";
  static constexpr char kKWalletMethodNetworkWallet[] = "networkWallet";
  static constexpr char kKWalletMethodOpenAsync[] = "openAsync";
  static constexpr char kKWalletMethodReadPassword[] = "readPassword";
  static constexpr char kKWalletMethodClose[] = "close";
  static constexpr char kKWalletMethodHasFolder[] = "hasFolder";
  static constexpr char kKWalletMethodCreateFolder[] = "createFolder";
  static constexpr char kKWalletMethodHasEntry[] = "hasEntry";
  static constexpr char kKWalletMethodWritePassword[] = "writePassword";

  static constexpr char kKWalletSignalWalletAsyncOpened[] = "walletAsyncOpened";

  static constexpr char kDefaultAlias[] = "default";

  static constexpr char kBackendPrefName[] =
      "os_crypt.freedesktop_secret.backend";

  // These constants are duplicated from the sync backend.
  static constexpr char kApplicationAttributeKey[] = "application";
  static constexpr char kSchemaAttributeKey[] = "xdg:schema";
  static constexpr char kSchemaAttributeValue[] =
      "chrome_libsecret_os_crypt_password_v2";

  static constexpr char kAlgorithmPlain[] = "plain";
  static constexpr char kInputPlain[] = "";
  static constexpr char kMimePlain[] = "text/plain";

  static constexpr char kSecretCollectionLabelProperty[] =
      "org.freedesktop.Secret.Collection.Label";
  static constexpr char kSecretItemAttributesProperty[] =
      "org.freedesktop.Secret.Item.Attributes";
  static constexpr char kSecretItemLabelProperty[] =
      "org.freedesktop.Secret.Item.Label";
  static constexpr char kDefaultCollectionLabel[] = "Default Keyring";
  static constexpr char kLabelProperty[] = "Label";

  static constexpr char kKWalletDService[] = "org.kde.kwalletd";
  static constexpr char kKWalletDPath[] = "/modules/kwalletd";
  static constexpr char kKWalletD5Service[] = "org.kde.kwalletd5";
  static constexpr char kKWalletD5Path[] = "/modules/kwalletd5";
  static constexpr char kKWalletD6Service[] = "org.kde.kwalletd6";
  static constexpr char kKWalletD6Path[] = "/modules/kwalletd6";

  static constexpr int kKWalletInvalidHandle = -1;
  static constexpr int kKWalletInvalidTransactionId = -1;

#if BUILDFLAG(GOOGLE_CHROME_BRANDING)
  static constexpr char kKWalletFolder[] = "Chrome Keys";
  static constexpr char kKeyName[] = "Chrome Safe Storage";
  static constexpr char kAppName[] = "chrome";
#else
  static constexpr char kKWalletFolder[] = "Chromium Keys";
  static constexpr char kKeyName[] = "Chromium Safe Storage";
  static constexpr char kAppName[] = "chromium";
#endif

  // Starts initializing `backend` and sets `backend_` to it. Returns false if
  // `backend` isn't a known password store.
  bool InitializeBackend(const std::string& backend);
  // Called if `backend_` isn't installed or is disabled. If it was remembered,
  // the desktop environment's default is used instead. Otherwise, fails.
  void OnBackendUnavailable();
  // Called if `backend_` doesn't have a secret yet. Returns false and fails if
  // no new secret may be created in it.
  bool CanCreateSecret();

  void InitializeFreedesktopSecretService();
  void OnServiceStarted(std::optional<bool> service_started);
  void OnReadAliasDefault(dbus_utils::CallMethodResultSig<"o"> collection_path);
  void OnGetCollectionLabelResponse(
      dbus_utils::CallMethodResultSig<"v"> variant);
  void OnCreateCollection(
      std::optional<dbus::ObjectPath> create_collection_reply);
  void OnUnlock(
      std::optional<std::vector<dbus::ObjectPath>> unlocked_collection);
  void OnUnlockItems(
      const dbus::ObjectPath& item_path,
      std::optional<std::vector<dbus::ObjectPath>> unlocked_items);
  void OnOpenSession(dbus_utils::CallMethodResultSig<"vo"> session_reply);
  // Called with the secret's items in the default collection. If there are
  // none, all collections are searched.
  void OnSearchItems(dbus_utils::CallMethodResultSig<"ao"> results);
  void OnSearchAllItems(dbus_utils::CallMethodResultSig<"aoao"> results);
  void UnlockItem(const dbus::ObjectPath& item_path);
  void OnGetSecrets(
      dbus::ObjectPath expected_item_path,
      dbus_utils::CallMethodResultSig<"a{o(oayays)}"> secrets_reply);

  // KWallet password storage
  void InitializeKWallet(const char* kwallet_service, const char* kwallet_path);
  void OnKWalletServiceStarted(std::optional<bool> has_owner);
  void OnKWalletIsEnabled(dbus_utils::CallMethodResultSig<"b"> is_enabled);
  void OnKWalletNetworkWallet(dbus_utils::CallMethodResultSig<"s"> wallet_name);
  void OnKWalletOpenAsync(dbus_utils::CallMethodResultSig<"i"> t_id);
  void OnKWalletWalletAsyncOpened(
      dbus_utils::ConnectToSignalResultSig<"ii"> result);
  void OnSignalConnected(const std::string& interface_name,
                         const std::string& signal_name,
                         bool connected);
  void OnKWalletOpen(int32_t handle);
  void OnKWalletHasFolder(dbus_utils::CallMethodResultSig<"b"> has_folder);
  void OnKWalletCreateFolder(dbus_utils::CallMethodResultSig<"b"> success);
  void OnKWalletHasEntry(dbus_utils::CallMethodResultSig<"b"> has_entry);
  void OnKWalletReadPassword(dbus_utils::CallMethodResultSig<"s"> secret_reply);
  void GenerateAndWriteKWalletPassword();
  void OnKWalletWritePassword(
      scoped_refptr<base::RefCountedMemory> generated_secret,
      dbus_utils::CallMethodResultSig<"i"> return_code);

  void UnlockDefaultCollection();
  void OpenSession();
  void CreateItem(scoped_refptr<base::RefCountedMemory> secret);
  void OnCreateItem(scoped_refptr<base::RefCountedMemory> secret,
                    std::optional<dbus::ObjectPath> created_item);
  void DeriveKeyFromSecret(base::span<const uint8_t> secret);
  void FinalizeSuccess(Encryptor::Key key);
  void FinalizeFailure(KeyError error = KeyError::kPermanentlyUnavailable);
  void CloseSession();

  // Calls a method with `kMethodCallTimeout`. If the backend doesn't reply in
  // time, initialization fails with `KeyError::kTemporarilyUnavailable` and
  // `callback` is not run.
  template <dbus_utils::SignatureLiteral ArgsSignature,
            dbus_utils::SignatureLiteral RetsSignature>
  void CallMethod(
      dbus::ObjectProxy* proxy,
      const std::string& interface,
      const std::string& method,
      base::OnceCallback<void(dbus_utils::CallMethodResultSig<RetsSignature>)>
          callback,
      const auto&... args);
  template <dbus_utils::SignatureLiteral RetsSignature>
  void OnMethodReply(
      base::OnceCallback<void(dbus_utils::CallMethodResultSig<RetsSignature>)>
          callback,
      dbus_utils::CallMethodResultSig<RetsSignature> result);

  // Returns a callback for `Prompter` to run when the backend doesn't reply to
  // a method call.
  base::OnceClosure GetBackendUnresponsiveCallback();

  raw_ptr<dbus::ObjectProxy> default_collection_proxy_ = nullptr;
  raw_ptr<dbus::ObjectProxy> session_proxy_ = nullptr;
  bool session_opened_ = false;

  // For KWallet password storage
  raw_ptr<dbus::ObjectProxy> kwallet_proxy_ = nullptr;
  int32_t kwallet_handle_ = kKWalletInvalidHandle;
  int32_t kwallet_transaction_id_ = kKWalletInvalidTransactionId;

  const std::string password_store_;
  const std::string product_name_;
  const raw_ptr<PrefService> local_state_;
  scoped_refptr<dbus::Bus> bus_;
  KeyCallback key_callback_;

  // The password store used by the current GetKey() call.
  std::string backend_;
  // True if `backend_` was remembered from a previous run and isn't the
  // desktop environment's default. Its secret should then already exist. If
  // it doesn't, it may be in a keyring that doesn't provide the D-Bus service
  // in this session, e.g. if KWallet rather than GNOME Keyring provides
  // org.freedesktop.secrets, so no new secret is created.
  bool using_saved_backend_ = false;

  std::string secret_for_testing_;

  SEQUENCE_CHECKER(sequence_checker_);

  base::WeakPtrFactory<FreedesktopSecretKeyProvider> weak_ptr_factory_{this};
};

}  // namespace os_crypt_async

#endif  // COMPONENTS_OS_CRYPT_ASYNC_BROWSER_FREEDESKTOP_SECRET_KEY_PROVIDER_H_
