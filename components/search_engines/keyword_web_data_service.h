// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_SEARCH_ENGINES_KEYWORD_WEB_DATA_SERVICE_H__
#define COMPONENTS_SEARCH_ENGINES_KEYWORD_WEB_DATA_SERVICE_H__

#include <stddef.h>
#include <stdint.h>

#include "base/memory/raw_ptr.h"
#include "base/memory/scoped_refptr.h"
#include "base/timer/timer.h"
#include "components/country_codes/country_codes.h"
#include "components/regional_capabilities/regional_capabilities_country_id.h"
#include "components/search_engines/keyword_table.h"
#include "components/search_engines/template_url_id.h"
#include "components/webdata/common/web_data_service_base.h"

namespace base {
class SequencedTaskRunner;
}

class WebDatabaseService;
struct TemplateURLData;

struct WDKeywordsResult {
  WDKeywordsResult();
  WDKeywordsResult(const WDKeywordsResult&);
  WDKeywordsResult& operator=(const WDKeywordsResult&);
  ~WDKeywordsResult();

  KeywordTable::Keywords keywords;

  // At least one row with a positive prepopulate_id was rejected because its
  // hash could not be decrypted or used a disallowed weak algorithm, and was
  // removed during this `GetKeywords()` read. This is a one-shot signal for the
  // current result rather than durable state; callers should reconcile the
  // regional built-in engine set from authoritative data using this
  // `WDKeywordsResult`, even when keyword metadata is current.
  bool needs_prepopulated_reconciliation = false;

  // At least one row with a positive starter_pack_id was rejected because its
  // hash could not be decrypted or used a disallowed weak algorithm (regardless
  // of prepopulate_id) and was removed during this `GetKeywords()` read. As
  // above, callers should reconcile the starter pack engine set from this
  // `WDKeywordsResult` even when starter pack metadata is current.
  bool needs_starter_pack_reconciliation = false;

  // Context qualifying the built-in keywords and starter pack engines data.
  struct Metadata {
    // Version number of the most recent prepopulate data that has been merged
    // into the current keyword data.
    int builtin_keyword_data_version = 0;

    // Country associated with the keywords data, stored as a country ID,
    // see `country_codes::CountryId()`.
    std::optional<regional_capabilities::CountryIdHolder>
        builtin_keyword_country;

    KeywordTable::PrepopulatedEngineMigrationSet
        prepopulated_engines_migration_state;

    // Version number of the most recent starter pack data that has been merged
    // into the current keyword data.
    int starter_pack_version = 0;

    Metadata();
    Metadata(const Metadata&);
    Metadata& operator=(const Metadata&);
    ~Metadata();

    // Whether any metadata associated with the keywords bundle is set.
    bool HasBuiltinKeywordData() const {
      return builtin_keyword_data_version != 0 ||
             builtin_keyword_country.has_value() ||
             !prepopulated_engines_migration_state.empty();
    }

    // Whether any metadata associated with the starter pack bundle is set.
    bool HasStarterPackData() const { return starter_pack_version != 0; }
  };
  Metadata metadata;
};

class WebDataServiceConsumer;

// KeywordWebDataService is a specialization of WebDataServiceBase that manages
// the keywords table. It is responsible for persisting search engine data to
// the web database and is used by the TemplateURLService to load and save
// search engine information. All database operations are performed on a
// background thread.
class KeywordWebDataService : public WebDataServiceBase {
 public:
  // Instantiate this to turn on batch mode on the provided |service|
  // until the scoper is destroyed.  When batch mode is on, calls to any of the
  // three keyword table modification functions below will result in locally
  // queueing the operation; on setting this back to false, after a short delay,
  // all the modifications will be performed at once.  This is a performance
  // optimization; see comments on KeywordTable::PerformOperations().
  //
  // If multiple scopers are in-scope simultaneously, batch mode will only be
  // exited when all are destroyed.  If |service| is NULL, the object will do
  // nothing.
  class BatchModeScoper {
   public:
    explicit BatchModeScoper(KeywordWebDataService* service);

    BatchModeScoper(const BatchModeScoper&) = delete;
    BatchModeScoper& operator=(const BatchModeScoper&) = delete;

    ~BatchModeScoper();

   private:
    raw_ptr<KeywordWebDataService> service_;
  };

  KeywordWebDataService(
      scoped_refptr<WebDatabaseService> wdbs,
      scoped_refptr<base::SequencedTaskRunner> ui_task_runner);

  KeywordWebDataService(const KeywordWebDataService&) = delete;
  KeywordWebDataService& operator=(const KeywordWebDataService&) = delete;

  // As the database processes requests at a later date, all deletion is done on
  // the background sequence.
  //
  // Many of the keyword related methods do not return a handle. This is because
  // the caller (TemplateURLService) does not need to know when the request is
  // done.

  void AddKeyword(const TemplateURLData& data);
  void RemoveKeyword(TemplateURLID id);
  void UpdateKeyword(const TemplateURLData& data);

  // Fetches the keywords.
  // On success, consumer is notified with WDResult<KeywordTable::Keywords>.
  Handle GetKeywords(WebDataServiceConsumer* consumer);

  // Sets the version of the builtin keyword data.
  void SetBuiltinKeywordDataVersion(int version);

  // Sets the country ID associated with the builtin keyword data.
  void SetBuiltinKeywordCountry(country_codes::CountryId country_id);

  // Sets the version of the starter pack keywords.
  void SetStarterPackKeywordVersion(int version);

  void SetPrepopulatedEnginesMigrationState(
      KeywordTable::PrepopulatedEngineMigrationSet migration_state);

  // WebDataServiceBase:
  void ShutdownOnUISequence() override;

 protected:
  ~KeywordWebDataService() override;

 private:
  // Called by the BatchModeScoper (see comments there).
  void AdjustBatchModeLevel(bool entering_batch_mode);

  // Schedules a task to commit any |queued_keyword_operations_| immediately.
  void CommitQueuedOperations();

  size_t batch_mode_level_ = 0;
  KeywordTable::Operations queued_keyword_operations_;
  base::RetainingOneShotTimer timer_;  // Used to commit updates no more often
                                       // than every five seconds.
};

#endif  // COMPONENTS_SEARCH_ENGINES_KEYWORD_WEB_DATA_SERVICE_H__
