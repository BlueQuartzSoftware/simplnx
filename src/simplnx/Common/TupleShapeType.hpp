#pragma once

#include "simplnx/simplnx_export.hpp"

#include "simplnx/Common/Aliases.hpp"
#include "simplnx/Common/Result.hpp"

#include <nonstd/span.hpp>

#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace nx::core
{
/** A resolved count. Explicit access to value prevents numeric comparisons on the optional itself. */
struct KnownTupleCount
{
  usize value;
};

/** An absent count depends on execution. A present count may be zero. */
using TupleCountType = std::optional<KnownTupleCount>;

/** @brief Requires a concrete count for storage access. Throws std::logic_error if execution has not determined it. */
[[nodiscard]] inline usize RequireTupleCount(TupleCountType count)
{
  if(!count.has_value())
  {
    throw std::logic_error("The tuple count is execution-dependent");
  }
  return count->value;
}

/** @brief Resolves an execution input or reports which input still needs a concrete tuple count. */
[[nodiscard]] SIMPLNX_EXPORT Result<usize> ResolveTupleCount(TupleCountType count, const std::string& name);

/** @brief Formats known counts as decimal numbers and labels unresolved counts explicitly. */
[[nodiscard]] SIMPLNX_EXPORT std::string FormatTupleCount(TupleCountType count);

namespace detail
{
/** @brief Multiplies resolved counts without allowing an allocation size to wrap. */
[[nodiscard]] inline usize CheckedElementCount(usize tuples, usize components)
{
  if(components != 0 && tuples > std::numeric_limits<usize>::max() / components)
  {
    throw std::overflow_error("The number of array elements exceeds the range of usize");
  }
  return tuples * components;
}
} // namespace detail

/** @brief Returns the concrete element count, or nullopt while the tuple count is unknown.
 * @throws std::overflow_error If the element count exceeds the range of usize.
 */
[[nodiscard]] inline std::optional<usize> ComputeElementCount(TupleCountType count, usize components)
{
  if(!count.has_value())
  {
    return std::nullopt;
  }
  return detail::CheckedElementCount(count->value, components);
}

enum class ShapeComparison
{
  Equal,
  Different,
  Undetermined
};

/** @brief Compares known counts even if other counts are unresolved. A known mismatch always wins. */
[[nodiscard]] SIMPLNX_EXPORT ShapeComparison CompareTupleCounts(nonstd::span<const TupleCountType> counts);

/**
 * @brief Describes either concrete tuple dimensions or a shape that execution will determine.
 *
 * A concrete shape owns its dimensions in slowest-to-fastest order. Its count is checked
 * once at construction. Copy the shape itself to preserve uncertainty in derived outputs.
 */
// NOLINTNEXTLINE(cppcoreguidelines-special-member-functions) The by-value assignment operator is both the copy and the move assignment.
class SIMPLNX_EXPORT TupleShapeType
{
public:
  static constexpr int32 k_EmptyDimensions = -79011;
  static constexpr int32 k_UnresolvedCount = -79012;
  static constexpr int32 k_InvalidArray = -79013;
  static constexpr int32 k_CountMismatch = -79014;

  /**
   * @brief Constructs a concrete tuple shape. Use Create() for runtime dimensions in preflight.
   * @throws std::invalid_argument if dimensions is empty.
   * @throws std::overflow_error if the tuple count exceeds the range of usize.
   */
  explicit TupleShapeType(const ShapeType& dimensions);

  /**
   * @brief Validates concrete dimensions without allocating array values.
   * @param dimensions Tuple dimensions. A zero extent gives a known count of zero.
   * @param name Identifies the shape in diagnostics.
   * @return A concrete shape or an error for missing dimensions or an unrepresentable tuple count.
   */
  [[nodiscard]] static Result<TupleShapeType> Create(const ShapeType& dimensions, const std::string& name);

  /**
   * @brief Constructs a known rank-zero shape with one tuple and an empty dimensions view.
   * Use this for scalar storage. A shape of {1} has the same count but one axis.
   */
  [[nodiscard]] static TupleShapeType Scalar() noexcept
  {
    TupleShapeType scalar;
    scalar.m_Known = KnownShape{.dimensions = {}, .count = {1}};
    return scalar;
  }

  /**
   * @brief Converts concrete storage metadata. An empty list of extents denotes a rank-zero scalar.
   * @throws std::overflow_error If the product exceeds the range of usize.
   */
  [[nodiscard]] static TupleShapeType FromStorage(const ShapeType& dimensions)
  {
    return dimensions.empty() ? Scalar() : TupleShapeType(dimensions);
  }

  /**
   * @brief Borrows the extents for operations on concrete storage. The lifetime matches dimensions().
   * @throws std::logic_error If the dimensions are still execution-dependent.
   */
  [[nodiscard]] const ShapeType& requireDimensions() const&
  {
    if(!m_Known.has_value())
    {
      throw std::logic_error("The tuple dimensions are execution-dependent");
    }
    return m_Known->dimensions;
  }
  const ShapeType& requireDimensions() const&& = delete;

  /**
   * @brief Copies concrete extents for modification or transfer to an owning container.
   * @throws std::logic_error If the dimensions are still execution-dependent.
   */
  [[nodiscard]] ShapeType copyDimensions() const
  {
    return requireDimensions();
  }

  /** @brief Constructs a shape with no dimensions or count until execution. */
  [[nodiscard]] static TupleShapeType ExecutionDependent() noexcept
  {
    return {};
  }

  /** @brief Returns the checked product of the dimensions or std::nullopt for an execution-dependent shape. */
  [[nodiscard]] TupleCountType getNumberOfTuples() const noexcept
  {
    if(!m_Known.has_value())
    {
      return std::nullopt;
    }
    return m_Known->count;
  }

  /**
   * @brief Returns a read-only view of the dimensions or std::nullopt for an execution-dependent shape.
   * The view expires when this shape is assigned to, moved from or destroyed.
   */
  [[nodiscard]] std::optional<nonstd::span<const usize>> dimensions() const& noexcept
  {
    if(!m_Known.has_value())
    {
      return std::nullopt;
    }
    return nonstd::span<const usize>(m_Known->dimensions);
  }
  std::optional<nonstd::span<const usize>> dimensions() const&& = delete;

  /** @brief Compares the counts irrespective of rank. Either unresolved operand gives Undetermined. */
  [[nodiscard]] ShapeComparison compareTupleCount(const TupleShapeType& other) const noexcept
  {
    if(!m_Known.has_value() || !other.m_Known.has_value())
    {
      return ShapeComparison::Undetermined;
    }
    return m_Known->count.value == other.m_Known->count.value ? ShapeComparison::Equal : ShapeComparison::Different;
  }

  /** @brief Compares rank and ordered extents. Either unresolved operand gives Undetermined. */
  [[nodiscard]] ShapeComparison compareShape(const TupleShapeType& other) const noexcept
  {
    if(!m_Known.has_value() || !other.m_Known.has_value())
    {
      return ShapeComparison::Undetermined;
    }
    return m_Known->dimensions == other.m_Known->dimensions ? ShapeComparison::Equal : ShapeComparison::Different;
  }

  ~TupleShapeType() noexcept = default;
  TupleShapeType(const TupleShapeType&) = default;

  /** @brief Transfers the complete shape and leaves the source execution-dependent. */
  TupleShapeType(TupleShapeType&& other) noexcept
  : m_Known(std::exchange(other.m_Known, std::nullopt))
  {
  }

  /** @brief Assigns a complete shape. A failed copy of the argument leaves this shape unchanged. */
  TupleShapeType& operator=(TupleShapeType other) noexcept
  {
    m_Known = std::exchange(other.m_Known, std::nullopt);
    return *this;
  }

private:
  TupleShapeType() = default;

  struct KnownShape
  {
    ShapeType dimensions;
    KnownTupleCount count;
  };

  std::optional<KnownShape> m_Known;
};
} // namespace nx::core
