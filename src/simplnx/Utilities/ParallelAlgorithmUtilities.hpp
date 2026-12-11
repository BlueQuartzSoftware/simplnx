#pragma once

#include "simplnx/Common/Types.hpp"

#include <fmt/format.h>

#include <stdexcept>
#include <utility>

namespace nx::core
{
template <template <class> class ClassT, class ArrayTypeOptions = ArrayUseAllTypesType, class ParallelRunnerT, class... ArgsT>
auto ExecuteParallelFunction(DataType dataType, ParallelRunnerT&& runner, ArgsT&&... args)
{
  if constexpr(ArrayTypeOptions::k_UsingBoolean)
  {
    if(dataType == DataType::boolean)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<bool>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt8)
  {
    if(dataType == DataType::int8)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<int8>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt16)
  {
    if(dataType == DataType::int16)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<int16>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt32)
  {
    if(dataType == DataType::int32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<int32>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingInt64)
  {
    if(dataType == DataType::int64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<int64>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt8)
  {
    if(dataType == DataType::uint8)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<uint8>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt16)
  {
    if(dataType == DataType::uint16)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<uint16>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt32)
  {
    if(dataType == DataType::uint32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<uint32>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingUInt64)
  {
    if(dataType == DataType::uint64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<uint64>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingFloat32)
  {
    if(dataType == DataType::float32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<float32>(std::forward<ArgsT>(args)...));
    }
  }
  if constexpr(ArrayTypeOptions::k_UsingFloat64)
  {
    if(dataType == DataType::float64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(ClassT<float64>(std::forward<ArgsT>(args)...));
    }
  }
}

/**
 * @brief This function calls a functor operator() to generate a body then feeds that body to the runner to execute
 * @tparam FuncT The type (Name) of the functor struct
 * @tparam ArrayTypeOptions This is from type utilities allows for type gating e.g. NoBooleanType (see usages for clarity)
 * @tparam ParallelRunnerT This is the type of runner, Either TaskRunner or some form of ParallelDataAlgorithm expected
 * @tparam ArgsT The types of the args to be forwarded to the functor (determined implicitly)
 * @param func This is the functor responsible for creating and returning the parallel class to be executed
 * (essentially it is a wrapper (the struct itself) with a factory function (the operator() method) for templated classes)
 * @param dataType This is the enum for the typing passed to the functor
 * @param runner This is the actual parallel runner object. Keep in mind this will be passing a range arg in operator() call to your
 * parallel class if it inherits from ParallelDataAlgorithm or no args if it is a ParallelTaskAlgorithm
 * @param args These are the args perfect-forwarded to your functor's operator() function
 * @return
 */
template <class FuncT, class ArrayTypeOptions = ArrayUseAllTypesType, class ParallelRunnerT, class... ArgsT>
auto ExecuteParallelFunctor(FuncT&& func, DataType dataType, ParallelRunnerT&& runner, ArgsT&&... args)
{
  switch(dataType)
  {
  case DataType::boolean: {
    if constexpr(ArrayTypeOptions::k_UsingBoolean)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<bool>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::int8: {
    if constexpr(ArrayTypeOptions::k_UsingInt8)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<int8>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::int16: {
    if constexpr(ArrayTypeOptions::k_UsingInt16)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<int16>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::int32: {
    if constexpr(ArrayTypeOptions::k_UsingInt32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<int32>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::int64: {
    if constexpr(ArrayTypeOptions::k_UsingInt64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<int64>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::uint8: {
    if constexpr(ArrayTypeOptions::k_UsingUInt8)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<uint8>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::uint16: {
    if constexpr(ArrayTypeOptions::k_UsingUInt16)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<uint16>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::uint32: {
    if constexpr(ArrayTypeOptions::k_UsingUInt32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<uint32>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::uint64: {
    if constexpr(ArrayTypeOptions::k_UsingUInt64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<uint64>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::float32: {
    if constexpr(ArrayTypeOptions::k_UsingFloat32)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<float32>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  case DataType::float64: {
    if constexpr(ArrayTypeOptions::k_UsingFloat64)
    {
      return std::forward<ParallelRunnerT>(runner).template execute<>(std::forward<FuncT>(func).template operator()<float64>(std::forward<ArgsT>(args)...));
    }
    break;
  }
  default: {
    throw std::runtime_error(fmt::format("nx::core::{}: Error: Invalid DataType. {}:{}", __func__, __FILE__, __LINE__));
  }
  }

  throw std::runtime_error(fmt::format("nx::core::{}: Error: Valid DataType, but the template declaration has this as a restricted type. {}:{}", __func__, __FILE__, __LINE__));
}
} // namespace nx::core
