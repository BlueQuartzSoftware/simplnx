#include "SimplnxCore/utils/ReadStlFileLayout.hpp"

#include <catch2/catch.hpp>

#include <limits>

using namespace nx::core;

TEST_CASE("SimplnxCore::ReadStlFileLayout: Triangle offsets", "[SimplnxCore][ReadStlFileFilter]")
{
  const read_stl_file_detail::TriangleOffsets secondTriangle(1);
  CHECK(secondTriangle.face == 3);
  CHECK(secondTriangle.coordinate == 9);

  if constexpr(sizeof(usize) > sizeof(uint32))
  {
    const auto preceding = read_stl_file_detail::TriangleOffsets(238609293);
    CHECK(preceding.coordinate + 8 == 2147483645ULL);

    const auto coordinateBoundary = read_stl_file_detail::TriangleOffsets(238609294);
    CHECK(coordinateBoundary.coordinate == 2147483646ULL);
    CHECK(coordinateBoundary.coordinate + 2 == 2147483648ULL);

    const auto faceBoundary = read_stl_file_detail::TriangleOffsets(715827882);
    CHECK(faceBoundary.face + 2 == 2147483648ULL);

    const auto lastTriangle = read_stl_file_detail::TriangleOffsets(2147483646);
    CHECK(lastTriangle.coordinate + 8 == 19327352822ULL);
    CHECK(lastTriangle.face + 2 == 6442450940ULL);
  }
}

TEST_CASE("SimplnxCore::ReadStlFileLayout: Array byte limit", "[SimplnxCore][ReadStlFileFilter]")
{
  const usize sizeCeiling = std::numeric_limits<uint32>::max();
  const usize maxTriangleCount = read_stl_file_detail::MaxTriangleCount(sizeCeiling);
  CHECK(maxTriangleCount == 119304647);
  CHECK(read_stl_file_detail::MaxTriangleCount(35) == 0);
  CHECK(read_stl_file_detail::MaxTriangleCount(36) == 1);
}
