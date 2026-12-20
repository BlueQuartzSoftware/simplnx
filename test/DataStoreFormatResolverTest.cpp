#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/DataStructure.hpp"
#include "simplnx/DataStructure/Geometry/ImageGeom.hpp"
#include "simplnx/DataStructure/Geometry/RectGridGeom.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"
#include "simplnx/DataStructure/IO/Generic/InMemoryFormatResolver.hpp"
#include "simplnx/Utilities/ArrayCreationUtilities.hpp"

#include <catch2/catch.hpp>

using namespace nx::core;

TEST_CASE("InMemoryFormatResolver always returns in-memory", "[Core][FormatResolver]")
{
  DataStructure dataStructure;
  const InMemoryFormatResolver resolver;
  // Direct (concrete-type) dispatch: always in-core, even for a 1 TB array.
  REQUIRE(resolver.resolveFormat(dataStructure, DataPath({"Foo"}), DataType::float32, 1ULL << 40).empty());
  // Through the interface pointer (the way it is actually used): virtual dispatch still yields in-core.
  const IDataStoreFormatResolver& asBase = resolver;
  REQUIRE(asBase.resolveFormat(dataStructure, DataPath({"Foo"}), DataType::float32, 1ULL << 40).empty());
  // Unknown size (e.g. an unpopulated NeighborList) is still in-core.
  REQUIRE(asBase.resolveFormat(dataStructure, DataPath({"Foo"}), DataType::int32, 0).empty());
}

namespace
{
// Test resolver that reports a fixed sentinel format so we can observe which resolver is consulted.
class FixedResolver : public nx::core::IDataStoreFormatResolver
{
public:
  explicit FixedResolver(std::string fmt)
  : m_Fmt(std::move(fmt))
  {
  }
  std::string resolveFormat(const nx::core::DataStructure& /*dataStructure*/, const nx::core::DataPath& /*arrayPath*/, nx::core::DataType /*numericType*/,
                            nx::core::uint64 /*dataSizeBytes*/) const override
  {
    return m_Fmt;
  }

private:
  std::string m_Fmt;
};
} // namespace

TEST_CASE("DataStructure resolver: per-instance policies remain isolated and copy", "[Core][FormatResolver]")
{
  DataStructure a;
  DataStructure b;
  a.setFormatResolver(std::make_shared<FixedResolver>("PER-A"));
  b.setFormatResolver(std::make_shared<FixedResolver>("PER-B"));

  const DataPath p({"x"});
  REQUIRE(a.formatResolver().resolveFormat(a, p, DataType::int32, 0) == "PER-A");
  REQUIRE(b.formatResolver().resolveFormat(b, p, DataType::int32, 0) == "PER-B");

  // A copy of b shares b's resolver (policy carries on copy).
  DataStructure bCopy = b;
  REQUIRE(bCopy.formatResolver().resolveFormat(bCopy, p, DataType::int32, 0) == "PER-B");
}

TEST_CASE("ResolveStorageFormat consults the resolver for every geometry parent", "[Core][FormatResolver]")
{
  DataStructure dataStructure;
  dataStructure.setFormatResolver(std::make_shared<FixedResolver>("RESOLVED"));

  auto* imagePtr = ImageGeom::Create(dataStructure, "Image");
  AttributeMatrix::Create(dataStructure, "CellData", TupleShapeType({10}), imagePtr->getId());
  const DataPath imgArrayPath({"Image", "CellData", "arr"});

  auto* triPtr = TriangleGeom::Create(dataStructure, "Tri");
  AttributeMatrix::Create(dataStructure, "VertexData", TupleShapeType({5}), triPtr->getId());
  const DataPath triArrayPath({"Tri", "VertexData", "arr"});

  DataGroup::Create(dataStructure, "Group");
  const DataPath grpArrayPath({"Group", "arr"});

  auto* rectGridPtr = RectGridGeom::Create(dataStructure, "RectGrid");
  AttributeMatrix::Create(dataStructure, "CellData2", TupleShapeType({8}), rectGridPtr->getId());
  const DataPath rectArrayPath({"RectGrid", "CellData2", "arr"});

  for(const DataPath& path : {imgArrayPath, triArrayPath, grpArrayPath, rectArrayPath})
  {
    CHECK(array_creation_utilities::ResolveStorageFormat(dataStructure, path, DataType::float32, 40, "") == "RESOLVED");
    CHECK(array_creation_utilities::ResolveStorageFormat(dataStructure, path, DataType::float32, 40, "EXPLICIT") == "EXPLICIT");
  }
}
