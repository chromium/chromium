// Copyright 2014 The Chromium Authors
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef MOJO_PUBLIC_CPP_BINDINGS_LIB_MAP_SERIALIZATION_H_
#define MOJO_PUBLIC_CPP_BINDINGS_LIB_MAP_SERIALIZATION_H_

#include <stddef.h>

#include <type_traits>
#include <utility>
#include <vector>

#include "base/check_op.h"
#include "base/compiler_specific.h"
#include "mojo/public/cpp/bindings/array_data_view.h"
#include "mojo/public/cpp/bindings/lib/array_serialization.h"
#include "mojo/public/cpp/bindings/lib/bindings_internal.h"
#include "mojo/public/cpp/bindings/lib/default_construct_tag_internal.h"
#include "mojo/public/cpp/bindings/lib/map_data_internal.h"
#include "mojo/public/cpp/bindings/lib/serialization_forward.h"
#include "mojo/public/cpp/bindings/map_data_view.h"

namespace mojo {
namespace internal {

template <typename MaybeConstUserType>
class MapReaderBase {
 public:
  using UserType = typename std::remove_const<MaybeConstUserType>::type;
  using Traits = MapTraits<UserType>;
  using MaybeConstIterator =
      decltype(Traits::GetBegin(std::declval<MaybeConstUserType&>()));

  MapReaderBase(MaybeConstUserType& input, size_t size)
      : iter_(Traits::GetBegin(input)), size_(size) {}
  ~MapReaderBase() = default;

  size_t GetSize() const { return size_; }

 protected:
  MaybeConstIterator iter_;
  const size_t size_;
};

// Used as the UserTypeReader template parameter of ArraySerializer.
template <typename MaybeConstUserType>
class MapKeyReader : public MapReaderBase<MaybeConstUserType> {
 public:
  using Base = MapReaderBase<MaybeConstUserType>;
  using Traits = typename Base::Traits;
  using MaybeConstIterator = typename Base::MaybeConstIterator;

  MapKeyReader(MaybeConstUserType& input, size_t size) : Base(input, size) {}
  ~MapKeyReader() = default;

  using GetNextResult =
      decltype(Traits::GetKey(std::declval<MaybeConstIterator&>()));
  GetNextResult GetNext() {
    GetNextResult key = Traits::GetKey(this->iter_);
    Traits::AdvanceIterator(this->iter_);
    return key;
  }
};

// Used as the UserTypeReader template parameter of ArraySerializer.
template <typename MaybeConstUserType>
class MapValueReader : public MapReaderBase<MaybeConstUserType> {
 public:
  using Base = MapReaderBase<MaybeConstUserType>;
  using Traits = typename Base::Traits;
  using MaybeConstIterator = typename Base::MaybeConstIterator;

  MapValueReader(MaybeConstUserType& input, size_t size) : Base(input, size) {}
  ~MapValueReader() = default;

  using GetNextResult =
      decltype(Traits::GetValue(std::declval<MaybeConstIterator&>()));
  GetNextResult GetNext() {
    GetNextResult value = Traits::GetValue(this->iter_);
    Traits::AdvanceIterator(this->iter_);
    return value;
  }
};

template <typename Key, typename Value, typename MaybeConstUserType>
struct Serializer<MapDataView<Key, Value>, MaybeConstUserType> {
  using UserType = typename std::remove_const<MaybeConstUserType>::type;
  using Traits = MapTraits<UserType>;
  using UserKey = typename Traits::Key;
  using UserValue = typename Traits::Value;
  using Data = typename MojomTypeTraits<MapDataView<Key, Value>>::Data;
  using KeyArraySerializer = ArraySerializer<ArrayDataView<Key>,
                                             std::vector<UserKey>,
                                             MapKeyReader<MaybeConstUserType>>;
  using ValueArraySerializer =
      ArraySerializer<ArrayDataView<Value>,
                      std::vector<UserValue>,
                      MapValueReader<MaybeConstUserType>>;

  MOJO_NOINLINE_UNLESS_OPTIMIZE_SIZE static void Serialize(
      MaybeConstUserType& input,
      MessageFragment<Data>& fragment,
      const ContainerValidateParams* validate_params) {
    DCHECK(validate_params->key_validate_params);
    DCHECK(validate_params->element_validate_params);
    if (CallIsNullIfExists<Traits>(input)) {
      return;
    }

    fragment.Allocate();
    const size_t size = Traits::GetSize(input);
    {
      MessageFragment<typename MojomTypeTraits<ArrayDataView<Key>>::Data>
          keys_fragment(fragment, offsetof(Data, keys));
      keys_fragment.AllocateArrayData(size);
      MapKeyReader<MaybeConstUserType> key_reader(input, size);
      KeyArraySerializer::SerializeElements(
          &key_reader, keys_fragment, validate_params->key_validate_params);
    }
    {
      MessageFragment<typename MojomTypeTraits<ArrayDataView<Value>>::Data>
          values_fragment(fragment, offsetof(Data, values));
      values_fragment.AllocateArrayData(size);
      MapValueReader<MaybeConstUserType> value_reader(input, size);
      ValueArraySerializer::SerializeElements(
          &value_reader, values_fragment,
          validate_params->element_validate_params);
    }
  }

  MOJO_NOINLINE_UNLESS_OPTIMIZE_SIZE static bool Deserialize(Data* input,
                                                             UserType* output,
                                                             Message* message) {
    if (!input) {
      return CallSetToNullIfExists<Traits>(output);
    }

    // SAFETY: Validated by the message validator.
    auto* keys_data = UNSAFE_BUFFERS(input->keys.Get());
    // SAFETY: Validated by the message validator.
    auto* values_data = UNSAFE_BUFFERS(input->values.Get());
    const size_t size = keys_data->size();
    DCHECK_EQ(size, values_data->size());
    Traits::SetToEmpty(output);

    for (size_t i = 0; i < size; ++i) {
      UserKey key = DefaultConstructElement<UserKey>();
      if (!KeyArraySerializer::DeserializeElement(keys_data, i, &key,
                                                  message)) {
        return false;
      }
      UserValue value = DefaultConstructElement<UserValue>();
      if (!ValueArraySerializer::DeserializeElement(values_data, i, &value,
                                                    message) ||
          !Traits::Insert(*output, std::move(key), std::move(value))) {
        return false;
      }
    }
    return true;
  }
};

}  // namespace internal
}  // namespace mojo

#endif  // MOJO_PUBLIC_CPP_BINDINGS_LIB_MAP_SERIALIZATION_H_
