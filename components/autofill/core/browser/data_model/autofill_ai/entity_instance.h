// Copyright 2025 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_AUTOFILL_AI_ENTITY_INSTANCE_H_
#define COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_AUTOFILL_AI_ENTITY_INSTANCE_H_

#include <stdint.h>

#include <optional>
#include <ostream>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "base/containers/flat_set.h"
#include "base/containers/span.h"
#include "base/time/time.h"
#include "base/types/optional_ref.h"
#include "base/types/pass_key.h"
#include "base/types/strong_alias.h"
#include "base/uuid.h"
#include "components/autofill/core/browser/autofill_format_string.h"
#include "components/autofill/core/browser/data_model/addresses/autofill_structured_address_component.h"
#include "components/autofill/core/browser/data_model/addresses/name_info.h"
#include "components/autofill/core/browser/data_model/autofill_ai/country_info.h"
#include "components/autofill/core/browser/data_model/autofill_ai/date_info.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type.h"
#include "components/autofill/core/browser/data_model/autofill_ai/entity_type_names.h"
#include "components/autofill/core/browser/field_types.h"
#include "components/autofill/core/common/is_required.h"
#include "third_party/abseil-cpp/absl/functional/overload.h"
#include "url/gurl.h"

namespace base::i18n {
class LanguageTag;
}  // namespace base::i18n

namespace sync_pb {
class AutofillValuableSpecifics;
}

namespace personal_context::proto {
class Entity;
class TypedValue;
}  // namespace personal_context::proto

namespace url {
class Origin;
}  // namespace url

namespace autofill {

// Entity and attribute types are blueprints for entity and attribute instances.
//
// For example, "passport" is an entity type and its attribute types include
// "name", "country", "issue date", "expiry date", etc.
//
// A specific passport is an entity instance, which has attribute instances with
// values such as "John Doe", "USA", "05/2019", "04/2029", etc.
//
// Entity instances are loaded and exposed by EntityDataManager.
class AttributeInstance;
struct AutofillFormatString;
class EntityInstance;
class EntityInstanceTestApi;
class EntityTable;
class WalletPassAccessManagerImpl;

// An attribute instance is a typed string value with additional metadata.
//
// That string may be decomposed into finer grained pieces of information. For
// example, a name like "John Doe" may consist of the given name "John" and the
// family name "Doe". See GetInfo().
//
// Every AttributeInstance is associated with an EntityInstance. Attributes are
// used to fill fields with information of certain types.
class AttributeInstance final {
 public:
  // Transparent less-than relation based on the AttributeType.
  struct CompareByType;

  // Comparator that ranks types by their priority for disambiguating different
  // instances of the same entity type, as specified in the schema.
  // `DisambiguationOrder(x, y) == true` means `x` has higher priority than `y`.
  static bool DisambiguationOrder(const AttributeInstance& lhs,
                                  const AttributeInstance& rhs);

  explicit AttributeInstance(AttributeType type);

  AttributeInstance(const AttributeInstance&);
  AttributeInstance& operator=(const AttributeInstance&);
  AttributeInstance(AttributeInstance&&);
  AttributeInstance& operator=(AttributeInstance&&);
  ~AttributeInstance();

  const AttributeType& type() const { return type_; }

  // Returns a string that contains all information stored in this attribute
  // instance, formatted according to the given `app_locale`.
  //
  // For more control over the return value, see GetInfo().
  std::u16string GetCompleteInfo(
      const base::i18n::LanguageTag& app_locale) const {
    return GetInfo(std::nullopt, app_locale, std::nullopt);
  }

  // Returns a string that contains the raw information stored in this attribute
  // instance.
  //
  // For more control over the return value, see GetRawInfo().
  std::u16string GetCompleteRawInfo() const { return GetRawInfo(std::nullopt); }

  // Returns the value or a part of it stored in this attribute instance.
  //
  // The `field_type`, `app_locale`, and `format_string` determine which part of
  // the value is returned and its format.
  //
  // If `field_type` is std::nullopt, the full value of the AttributeInstance is
  // returned. Pass any value from `type().field_subtypes()` to query subtypes
  // for AttributeInstances. Values outside of `type().field_subtypes()` are
  // gracefully treated like std::nullopt.
  //
  // The grammar of `format_string` is documented in `AutofillFormatString`.
  //
  // To get the complete value in default formatting, pass std::nullopt for both
  // `field_type` and `format_string`.
  // To get the value for an AutofillField `f`, the typical arguments are:
  // - `f.Type().GetAutofillAiType(type().entity_type())` for `field_type`.
  // - `f.format_string()` for `format_string`.
  std::u16string GetInfo(
      std::optional<FieldType> field_type,
      const base::i18n::LanguageTag& app_locale,
      base::optional_ref<const AutofillFormatString> format_string) const;

  // Same as `GetInfo` but returns the value as stored with no formatting
  // whatsoever.
  //
  // See GetInfo() for the meaning of `field_type`.
  std::u16string GetRawInfo(std::optional<FieldType> field_type) const;

  // Returns the verification status of a value stored in this attribute
  // instance for a specific `type`.
  //
  // See GetInfo() for the meaning of `field_type`.
  VerificationStatus GetVerificationStatus(
      std::optional<FieldType> field_type) const;

  // Returns a TypedValue representation of the attribute if available (e.g.,
  // country code for CountryInfo or calendar date for DateInfo).
  // If the attribute has no typed representation or is empty/unset, returns a
  // default-constructed TypedValue whose oneof value is not set. We return a
  // TypedValue by value (instead of std::optional<TypedValue>) so that
  // TypedValue can be forward-declared in this header without including the
  // protobuf header.
  personal_context::proto::TypedValue GetTypedValue() const;

  // Populates the attribute with a value for a specific `type`, according to a
  // given `app_locale`.
  //
  // See GetInfo() for the meaning of `field_type`.
  //
  // Currently, the `format_string` only matters for dates. Dates are updated
  // incrementally, e.g.,
  //   SetInfo(..., u"16", ...,
  //           AutofillFormatString::FromDateFormat(u"DD"), ...);
  // only changes the day and does not reset the month or year. If `value`
  // doesn't fully match the `format_string`, e.g.
  //   SetInfo(..., u"16/12/2022", ...,
  //           AutofillFormatString::FromDateFormat(u"DD"), ...);
  // the function is a no-op.
  // See AutofillField::format_string() for the grammar of format strings.
  void SetInfo(std::optional<FieldType> field_type,
               const std::u16string& value,
               const base::i18n::LanguageTag& app_locale,
               base::optional_ref<const AutofillFormatString> format_string,
               VerificationStatus status);

  // Similar to SetInfo() but without canonicalization: It does not accept
  // country names and does not format names. This function should only be used
  // by database logic and settings page logic.
  // TODO(crbug.com/389625753): Investigate merging SetInfo* and SetRawInfo*.
  void SetRawInfo(std::optional<FieldType> field_type,
                  const std::u16string& value,
                  VerificationStatus status);

  // This is a no-op for unstructured attributes, and for structured attributes
  // the function propagates changes in a component to its subcomponents. This
  // should be called when constructing a structured attribute object from
  // scratch (e.g., Loading the object from the database, creating an import
  // candidate).
  void FinalizeInfo();

  // Returns whether the stored value is a mask of the full value, e.g., it
  // contains the last four digits of the full value.
  bool masked() const { return masked_; }

  // Marks the attribute as masked.
  //
  // Since this does not perform any validation on the attribute value itself,
  // it must only be called by code that is certain that the attribute value
  // is indeed masked. The reason for not having a validation step is that
  // masking happens purely on the server and the masking algorithm is not
  // exposed to the client.
  class MarkAsMaskedPasskey {
   private:
    MarkAsMaskedPasskey() = default;
    friend class EntityTable;
    friend class WalletPassAccessManagerImpl;
    friend class FakeWalletPassAccessManager;
    friend std::optional<EntityInstance> CreateEntityInstanceFromSpecifics(
        const sync_pb::AutofillValuableSpecifics&);
    friend std::optional<EntityInstance> PersonalContextEntityToEntityInstance(
        const personal_context::proto::Entity&,
        bool);
  };
  void mark_as_masked(MarkAsMaskedPasskey) { masked_ = true; }

  friend bool operator==(const AttributeInstance& lhs,
                         const AttributeInstance& rhs) = default;

 private:
  friend class AttributeInstanceTestApi;

  using StateInfo = base::StrongAlias<class StateInfoTag, std::u16string>;
  using InfoStructure =
      std::variant<CountryInfo, DateInfo, NameInfo, StateInfo, std::u16string>;

  FieldType GetNormalizedFieldType(
      std::optional<FieldType> unnormalized_field_type) const;

  AttributeType type_;
  InfoStructure info_;
  bool masked_ = false;
};

struct AttributeInstance::CompareByType {
  using is_transparent = void;

  bool operator()(const AttributeInstance& lhs, AttributeType rhs) const {
    return lt(lhs.type().name(), rhs.name());
  }

  bool operator()(AttributeType lhs, const AttributeInstance& rhs) const {
    return lt(lhs.name(), rhs.type().name());
  }

  bool operator()(const AttributeInstance& lhs,
                  const AttributeInstance& rhs) const {
    return lt(lhs.type().name(), rhs.type().name());
  }

 private:
  bool lt(AttributeTypeName lhs, AttributeTypeName rhs) const {
    return std::to_underlying(lhs) < std::to_underlying(rhs);
  }
};

// An entity instance is a non-empty set of attribute instances with additional
// metadata. The type is an EntityType.
class EntityInstance final {
 public:
  // A globally unique identifier for entities.
  // Use `base::Uuid` whenever you can for new entities, as it would be
  // preferred to migrate from this to `base::Uuid`, which is currently not
  // possible unfortunately because some legacy entities still have IDs with
  // different formats.
  struct EntityId : public base::StrongAlias<struct EntityIdTag, std::string> {
   public:
    using base::StrongAlias<struct EntityIdTag, std::string>::StrongAlias;
    explicit EntityId(const base::Uuid uuid)
        : EntityId(uuid.AsLowercaseString()) {}
  };

  // Contains information about an entity's metadata stored in the
  // `entities_metadata` table.
  struct EntityMetadata {
    EntityInstance::EntityId guid;
    base::Time date_modified;
    int64_t use_count = 0;
    base::Time use_date;

    friend bool operator==(const EntityMetadata&,
                           const EntityMetadata&) = default;
  };

  // Controls whether the attributes of the entity instance can be edited by the
  // user.
  using AreAttributesReadOnly =
      base::StrongAlias<class AreAttributesReadOnlyTag, bool>;

  // These values are persisted to a database. Entries should not be renumbered
  // and numeric values should never be reused.
  // GENERATED_JAVA_ENUM_PACKAGE: org.chromium.components.autofill.autofill_ai
  enum class RecordType {
    // The entity was created/saved locally, it exists only in the local
    // `EntityTable`.
    kLocal = 0,
    // The entity is stored in Wallet and the current instance is only a local
    // copy. Changes happening locally or on the Wallet server are synced among
    // all local storages sharing this entity.
    kServerWallet = 1,
    // The entity provided by Personal Context.
    kPersonalContext = 2,
    kMaxValue = kPersonalContext,
  };

  // Defines record-type-specific payloads stored within `RecordTypeData`.
  // Specializations associate additional metadata with specific `RecordType`
  // values (e.g., extraction sources for `kPersonalContext`), while types with
  // no extra metadata remain empty.
  struct LocalRecordTypePayload {
    friend bool operator==(const LocalRecordTypePayload&,
                           const LocalRecordTypePayload&) = default;
  };
  struct WalletRecordTypePayload {
    // Returns `management_url` if `kAutofillAiWalletServerProvidedDeepLink` is
    // enabled and `management_url` is provided. Otherwise, returns the fallback
    // Wallet URL for an entity with `type` and `guid`.
    GURL GetManagementUrlWithFallback(EntityType type,
                                      const EntityId& guid) const;

    // Canonical management URL for this entity on wallet.google.com.
    // Empty if not provided by the server or before sync propagation.
    // Prefer calling `GetManagementUrlWithFallback()` when resolving a URL for
    // navigation.
    GURL management_url = internal::IsRequired();

    friend bool operator==(const WalletRecordTypePayload&,
                           const WalletRecordTypePayload&) = default;
  };
  struct PersonalContextRecordTypePayload {
    struct GmailSourceMetadata {
      std::string title;
      // Timestamp of the email message. May be null if the server omitted it.
      base::Time timestamp;
      friend bool operator==(const GmailSourceMetadata&,
                             const GmailSourceMetadata&) = default;
    };
    struct PhotosSourceMetadata {
      // Timestamp of the photo. May be null if the server omitted it, though
      // valid photos on mobile require a non-null timestamp.
      base::Time timestamp;
      friend bool operator==(const PhotosSourceMetadata&,
                             const PhotosSourceMetadata&) = default;
    };

    using SourceMetadata =
        std::variant<GmailSourceMetadata, PhotosSourceMetadata>;

    // Captures the provenance of an entity (e.g., its product source and URL).
    struct Source {
      // These values are persisted to logs. Entries should not be renumbered
      // and numeric values should never be reused.
      // GENERATED_JAVA_ENUM_PACKAGE: (
      //   org.chromium.components.autofill.autofill_ai)
      // GENERATED_JAVA_CLASS_NAME_OVERRIDE: SourceType
      enum class Type {
        // LINT.IfChange(SourceType)
        kGmail = 0,
        kPhotos = 1,
        kMaxValue = kPhotos,
        // LINT.ThenChange(/tools/metrics/histograms/metadata/autofill/enums.xml:AutofillAiSourceType)
      };

      GURL url;
      SourceMetadata metadata;

      // Derived from `metadata` so type and payload can never get out of sync.
      Type type() const {
        return std::visit(
            absl::Overload{
                [](const GmailSourceMetadata&) { return Type::kGmail; },
                [](const PhotosSourceMetadata&) { return Type::kPhotos; }},
            metadata);
      }

      // Timestamp of the underlying source record (email date or photo
      // capture time). Null if unknown.
      base::Time timestamp() const {
        return std::visit(
            absl::Overload{[](const GmailSourceMetadata& gmail) {
                             return gmail.timestamp;
                           },
                           [](const PhotosSourceMetadata& photos) {
                             return photos.timestamp;
                           }},
            metadata);
      }

      friend bool operator==(const Source&, const Source&) = default;
    };

    std::vector<Source> sources = internal::IsRequired();

    friend bool operator==(const PersonalContextRecordTypePayload&,
                           const PersonalContextRecordTypePayload&) = default;
  };
  using RecordTypeData = std::variant<LocalRecordTypePayload,
                                      WalletRecordTypePayload,
                                      PersonalContextRecordTypePayload>;

  // Categorizes different types of Google Wallet passes.
  enum class WalletPassType {
    // The entity is not supported as a Wallet pass (e.g., local entities, or
    // server types that are not supported by the Wallet integration).
    kUnsupported,
    // A private pass containing sensitive information (e.g. passport).
    kPrivate,
    // A public pass without sensitive information (e.g. flight reservation).
    kPublic,
  };

  // Categorizes different types of personal context entities.
  enum class PersonalContextSpiiType {
    // The entity is not supported as a personal context type (e.g., local
    // entities, or record types other than kPersonalContext).
    kUnsupported,
    // A personal context entity which might contain sensitive information
    // (e.g. passport, drivers license, national ID).
    kSpii,
    // A personal context entity which cannot contain sensitive information
    // (e.g. flight reservation, vehicle, order, shipment).
    kNoSpii,
  };

  // `attributes` must be non-empty and their type must be identical to `type`.
  EntityInstance(EntityType type,
                 base::flat_set<AttributeInstance,
                                AttributeInstance::CompareByType> attributes,
                 EntityId guid,
                 std::string nickname,
                 base::Time date_modified,
                 int64_t use_count,
                 base::Time use_date,
                 RecordTypeData record_type_data,
                 AreAttributesReadOnly are_attributes_read_only,
                 std::string frecency_override);

  EntityInstance(const EntityInstance&);
  EntityInstance& operator=(const EntityInstance&);
  EntityInstance(EntityInstance&&);
  EntityInstance& operator=(EntityInstance&&);
  ~EntityInstance();

  // Transparent less-than relation based on the the GUID.
  struct CompareByGuid;

  // Comparator that returns the entity with the higher frecency score.
  // If both entities have non-empty frecency override, the one with the lowest
  // lexicographical order of the override string will be first.
  // If one entity has a non-empty frecency override and the other does not,
  // the entity with the override will be first.
  struct FrecencyOrder {
   public:
    explicit FrecencyOrder(base::Time now);
    bool operator()(const EntityInstance& lhs, const EntityInstance& rhs) const;

   private:
    const base::Time now_;
  };

  // Comparator that ranks instances by their priority for import on form
  // submission.
  // `ImportOrder(x, y) == true` means `x` has higher priority than `y`.
  static bool ImportOrder(const EntityInstance& lhs, const EntityInstance& rhs);

  // Comparator that ranks instances by their priority for server migration on
  // form submission. `MigrationOrder(x, y) == true` means `x` has higher
  // priority than `y`.
  static bool MigrationOrder(const EntityInstance& lhs,
                             const EntityInstance& rhs);

  const EntityType& type() const { return type_; }

  // The attributes present in this instance.
  // This is a subset of the attributes supported by the entity type.
  base::span<const AttributeInstance> attributes() const LIFETIME_BOUND {
    return attributes_;
  }

  // Returns the instance of `a` if it is present.
  base::optional_ref<const AttributeInstance> attribute(AttributeType a) const
      LIFETIME_BOUND {
    CHECK_EQ(a.entity_type(), type_);
    auto it = attributes_.find(a);
    return it != attributes_.end() ? &*it : nullptr;
  }

  // Globally unique identifier of this entity.
  const EntityId& guid() const LIFETIME_BOUND { return metadata_.guid; }

  // The nickname assigned to this instance by the user.
  const std::string& nickname() const LIFETIME_BOUND { return nickname_; }

  // The latest time the instance, including any of its attributes, was edited.
  base::Time date_modified() const { return metadata_.date_modified; }

  // Updates the last time an entity was used to fill a form and
  // increases the entity use count.
  void RecordEntityUsed(base::Time date);

  // Returns the last time an entity was used to fill a form.
  base::Time use_date() const { return metadata_.use_date; }

  // Returns how many times an entity was used to fill a form.
  int64_t use_count() const { return metadata_.use_count; }

  // Returns the metadata for this instance.
  const EntityMetadata& metadata() const { return metadata_; }

  // Sets the metadata for this instance.
  void set_metadata(EntityMetadata metadata) {
    CHECK_EQ(guid(), metadata.guid);
    metadata_ = std::move(metadata);
  }

  // Returns true if the attributes of this entity instance cannot be edited by
  // the user.
  AreAttributesReadOnly are_attributes_read_only() const {
    return are_attributes_read_only_;
  }

  // Returns the type of storage used for the specific entity.
  RecordType record_type() const;

  // Returns the record type payload data for the specific entity.
  const RecordTypeData& record_type_data() const { return record_type_data_; }

  // Returns the ordering override for the specific entity.
  const std::string& frecency_override(
      base::PassKey<EntityTable> pass_key) const {
    return frecency_override_;
  }

  // Whether the instance's `record_type` indicates server side storage.
  bool IsServerInstance() const;

  struct EntityMergeability {
    EntityMergeability();
    EntityMergeability(std::vector<AttributeInstance> mergeable_attributes,
                       bool is_subset);
    EntityMergeability(const EntityMergeability&);
    EntityMergeability(EntityMergeability&&);
    EntityMergeability& operator=(const EntityMergeability&);
    EntityMergeability& operator=(EntityMergeability&&);
    ~EntityMergeability();

    // Given two instances (caller and parameter), this specifies the values of
    // the second instance which can be merged in the first one (caller). This
    // is not present if `is_subset` is true.
    std::vector<AttributeInstance> mergeable_attributes;

    bool is_subset = false;
  };

  // - If `newer` is a proper superset of `this`,
  //   `EntityMergeability::mergeable_attributes` contains the list of
  //   attributes that `newer` has, but `this` does not. These attributes can be
  //   set on `this` to update it.
  // - If `newer` is a proper subset of `this`,
  //   `EntityMergeability::mergeable_attributes` is empty and
  //   `EntityMergeability::is_subset` is `true`. In this case no saving or
  //   updating is required.
  // - If `newer` and `this` have a matching merge constraints, the values of
  //   `newer` should be merged into `this` and
  //   `EntityMergeability::mergeable_attributes` will not be empty.
  // - Otherwise, `newer` should be considered an independent entity.
  // TODO(389629676): This does not yet properly handle names and possibly
  // dates.
  EntityMergeability GetEntityMergeability(const EntityInstance& newer) const;

  // Returns true if `this` and `other` represent the same entity
  // based on their merge constraints.
  bool MatchesMergeConstraintsOf(const EntityInstance& other) const;

  // Returns true if all attributes of `this` are present in `other` with the
  // same values or if `this` is a proper subset of `other`.
  // When a masked attribute is compared to an unmasked one, only their suffixes
  // are compared.
  bool IsSubsetOf(const EntityInstance& other) const;

  // Returns whether any of the attributes is masked.
  //
  // Note that there can be entities for which
  // `IsMaskedEntity() == IsUnmaskedEntity() == false`.
  // These entities do not contain obfuscated attributes and can be safely
  // persisted to disk. Examples include: vehicle information, flight
  // reservation entities, passport entities without a saved number, etc.
  bool IsMaskedEntity() const;

  // Returns true if `this` has a maskable record type and contains at least
  // one unmasked obfuscated attribute. Unmasked entities are transient and
  // must never be persisted to disk.
  bool IsUnmaskedEntity() const;

  // Returns whether the entity's domain attribute (e.g., merchant domain for
  // orders or carrier domain for shipments) matches `origin` via extended
  // public suffix domain matching. Returns `false` for opaque origins, if the
  // entity type is not domain-constrained, or if the domain attribute is
  // missing or empty.
  bool IsAffiliatedWithOrigin(const url::Origin& origin) const;

  // Returns a copy of `this` with a new `id`.
  EntityInstance CopyWithNewEntityId(EntityId id) const;

  // Returns a copy of `this` with the given `record_type`.
  EntityInstance CopyWithNewRecordType(RecordType record_type) const;

  // Returns a copy of `this` where the attribute for `attribute.type()` is
  // replaced by `attribute`.
  EntityInstance CopyWithUpdatedAttribute(AttributeInstance attribute) const;

  // Note that since operator== is defaulted, contrary to `IsSubsetOf()`,
  // masked and unmasked attributes are considered distinct.
  friend bool operator==(const EntityInstance&,
                         const EntityInstance&) = default;

 private:
  friend class EntityInstanceTestApi;

  EntityType type_;
  base::flat_set<AttributeInstance, AttributeInstance::CompareByType>
      attributes_;
  std::string nickname_;
  EntityMetadata metadata_;
  RecordTypeData record_type_data_;
  AreAttributesReadOnly are_attributes_read_only_;
  std::string frecency_override_;
};

std::ostream& operator<<(std::ostream& os,
                         const EntityInstance::EntityMetadata& m);
std::ostream& operator<<(std::ostream& os, const AttributeInstance& a);
std::ostream& operator<<(
    std::ostream& os,
    const EntityInstance::PersonalContextRecordTypePayload::Source::Type& t);
std::ostream& operator<<(
    std::ostream& os,
    const EntityInstance::PersonalContextRecordTypePayload::Source& s);
std::ostream& operator<<(std::ostream& os, const EntityInstance::RecordType& t);
std::ostream& operator<<(std::ostream& os, const EntityInstance& e);

struct EntityInstance::CompareByGuid {
  using is_transparent = void;

  bool operator()(const EntityInstance& lhs, const EntityId& rhs) const {
    return lhs.guid() < rhs;
  }

  bool operator()(const EntityId& lhs, const EntityInstance& rhs) const {
    return lhs < rhs.guid();
  }

  bool operator()(const EntityInstance& lhs, const EntityInstance& rhs) const {
    return lhs.guid() < rhs.guid();
  }
};

// Returns the EntityInstance::WalletPassType of an entity with the given
// (`type`, `record_type`) combination.
constexpr EntityInstance::WalletPassType GetWalletPassType(
    EntityType type,
    EntityInstance::RecordType record_type) {
  if (record_type != EntityInstance::RecordType::kServerWallet) {
    return EntityInstance::WalletPassType::kUnsupported;
  }

  switch (type.name()) {
    case EntityTypeName::kDriversLicense:
    case EntityTypeName::kKnownTravelerNumber:
    case EntityTypeName::kNationalIdCard:
    case EntityTypeName::kPassport:
    case EntityTypeName::kRedressNumber:
      return EntityInstance::WalletPassType::kPrivate;
    case EntityTypeName::kFlightReservation:
    case EntityTypeName::kVehicle:
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
      return EntityInstance::WalletPassType::kPublic;
  }

  return EntityInstance::WalletPassType::kUnsupported;
}

// Returns the EntityInstance::PersonalContextSpiiType of an entity with the
// given (`type`, `record_type`) combination.
constexpr EntityInstance::PersonalContextSpiiType GetPersonalContextSpiiType(
    EntityType type,
    EntityInstance::RecordType record_type) {
  if (record_type != EntityInstance::RecordType::kPersonalContext) {
    return EntityInstance::PersonalContextSpiiType::kUnsupported;
  }

  switch (type.name()) {
    case EntityTypeName::kDriversLicense:
    case EntityTypeName::kNationalIdCard:
    case EntityTypeName::kPassport:
      return EntityInstance::PersonalContextSpiiType::kSpii;
    case EntityTypeName::kFlightReservation:
    case EntityTypeName::kVehicle:
    case EntityTypeName::kOrder:
    case EntityTypeName::kShipment:
      return EntityInstance::PersonalContextSpiiType::kNoSpii;
    case EntityTypeName::kKnownTravelerNumber:
    case EntityTypeName::kRedressNumber:
      return EntityInstance::PersonalContextSpiiType::kUnsupported;
  }

  return EntityInstance::PersonalContextSpiiType::kUnsupported;
}

// Returns whether `type` supports URL affiliations (e.g., `kOrder`,
// `kShipment`).
bool DoesEntityTypeSupportAffiliations(EntityType type);

}  // namespace autofill

#endif  // COMPONENTS_AUTOFILL_CORE_BROWSER_DATA_MODEL_AUTOFILL_AI_ENTITY_INSTANCE_H_
