#include "SimplnxCore/utils/StlUtilities.hpp"

#include <catch2/catch.hpp>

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

    const auto lastTriangle = read_stl_file_detail::TriangleOffsets(4294967294U);
    CHECK(lastTriangle.coordinate + 8 == 38654705654ULL);
    CHECK(lastTriangle.face + 2 == 12884901884ULL);
  }
}
