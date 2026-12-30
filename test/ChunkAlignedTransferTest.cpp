#include "simplnx/Utilities/ChunkAlignedTransfer.hpp"

#include <catch2/catch.hpp>

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using namespace nx::core;

namespace
{
struct ChunkAlignedPiece
{
  usize start_tuple;
  usize tuple_count;
  bool is_chunk_aligned;

  bool operator==(const ChunkAlignedPiece&) const = default;
};
} // namespace

namespace Catch
{
/**
 * @brief Prints a piece in assertion messages.
 */
template <>
struct StringMaker<ChunkAlignedPiece>
{
  static std::string convert(const ChunkAlignedPiece& piece)
  {
    return "{" + std::to_string(piece.start_tuple) + ", " + std::to_string(piece.tuple_count) + ", " + (piece.is_chunk_aligned ? "aligned" : "unaligned") + "}";
  }
};
} // namespace Catch

namespace
{
using PiecesType = std::vector<ChunkAlignedPiece>;

/**
 * @brief Plans a range and checks the structural contract before returning the plan.
 * @param tupleShape Row-major tuple shape.
 * @param chunkShape Chunk extent for each tuple dimension.
 * @param startTuple First flat tuple of the range.
 * @param tupleCount Number of tuples in the range.
 * @param maxTuples Largest permitted piece.
 * @return Pieces of the plan.
 */
PiecesType Plan(const ShapeType& tupleShape, const ShapeType& chunkShape, usize startTuple, usize tupleCount, usize maxTuples)
{
  PiecesType pieces;
  while(tupleCount > 0)
  {
    const usize count = ComputeNextChunkAlignedPiece(tupleShape, chunkShape, startTuple, tupleCount, maxTuples);
    REQUIRE(count > 0);
    REQUIRE(count <= std::min(tupleCount, std::max<usize>(1, maxTuples)));
    pieces.push_back({startTuple, count, IsChunkAlignedTupleRange(tupleShape, chunkShape, startTuple, count)});
    startTuple += count;
    tupleCount -= count;
  }
  return pieces;
}
} // namespace

TEST_CASE("ChunkAlignedTransfer classifies row-major tuple ranges", "[simplnx][ChunkAlignedTransfer]")
{
  SECTION("Every touched chunk lies entirely inside an accepted range")
  {
    // Enumerate every cell in each chunk without using the planner's row boundary tests.
    CHECK_FALSE(IsChunkAlignedTupleRange({4, 4}, {1, 2}, 2, 4));
    for(usize height = 1; height <= 5; ++height)
    {
      for(usize width = 1; width <= 6; ++width)
      {
        for(usize first = 0; first < 20; ++first)
        {
          for(usize end = first + 1; end <= 20; ++end)
          {
            if(!IsChunkAlignedTupleRange({4, 5}, {height, width}, first, end - first))
            {
              continue;
            }
            for(usize cell = first; cell < end; ++cell)
            {
              const usize row = cell / 5 / height * height;
              const usize column = cell % 5 / width * width;
              const usize last = (std::min<usize>(4, row + height) - 1) * 5 + std::min<usize>(5, column + width) - 1;
              REQUIRE(row * 5 + column >= first);
              REQUIRE(last < end);
            }
          }
        }
      }
    }
  }
  const ShapeType rowBand{3, 10, 8};
  const ShapeType rowBandChunk{1, 4, 8};

  SECTION("Row bands start and end on chunk boundaries or at the dataset end")
  {
    CHECK(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 0, 32));
    CHECK(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 64, 16));       // the last band of a slice is shorter
    CHECK(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 0, 240));       // whole slices
    CHECK(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 80, 160));      // slices 1 and 2
    CHECK_FALSE(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 8, 32));  // starts inside a band
    CHECK_FALSE(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 0, 24));  // ends inside a band
    CHECK_FALSE(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 64, 32)); // crosses into the next slice mid-band
    CHECK_FALSE(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 1, 7));   // part of one row
    CHECK_FALSE(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 0, 0));
  }

  SECTION("A slower dimension must hold one-index clamped chunks")
  {
    const ShapeType tupleShape{5, 4, 6};
    const ShapeType chunkShape{2, 2, 6};
    CHECK_FALSE(IsChunkAlignedTupleRange(tupleShape, chunkShape, 0, 12)); // two rows of slice 0; dimension 0 chunk is 2
    CHECK(IsChunkAlignedTupleRange(tupleShape, chunkShape, 0, 48));       // two whole slices
    CHECK(IsChunkAlignedTupleRange(tupleShape, chunkShape, 96, 12));      // slice 4 is a one-slice edge chunk
    CHECK(IsChunkAlignedTupleRange(tupleShape, chunkShape, 96, 24));      // the whole edge slice
    CHECK_FALSE(IsChunkAlignedTupleRange(tupleShape, chunkShape, 96, 6)); // one row inside a two-row chunk
  }

  SECTION("Single tuples are aligned only when every clamped chunk extent is one")
  {
    CHECK(IsChunkAlignedTupleRange({3, 4}, {1, 1}, 5, 1));
    CHECK(IsChunkAlignedTupleRange({3, 5}, {1, 2}, 4, 1)); // x = 4 is a one-tuple edge chunk
    CHECK_FALSE(IsChunkAlignedTupleRange({3, 5}, {1, 2}, 2, 1));
    CHECK_FALSE(IsChunkAlignedTupleRange({3, 5}, {2, 1}, 2, 1));
    CHECK(IsChunkAlignedTupleRange({3, 5}, {2, 1}, 12, 1)); // row 2 is a one-row edge chunk
  }

  SECTION("Chunk extents larger than the dataset are clamped")
  {
    CHECK(IsChunkAlignedTupleRange({10, 20}, {16, 64}, 0, 200));
    CHECK_FALSE(IsChunkAlignedTupleRange({10, 20}, {16, 64}, 0, 100));
    CHECK(IsChunkAlignedTupleRange({1000}, {4096}, 0, 1000));
    CHECK_FALSE(IsChunkAlignedTupleRange({1000}, {4096}, 0, 999));
  }

  SECTION("An invalid grid aligns nothing")
  {
    CHECK_FALSE(IsChunkAlignedTupleRange({100}, {}, 0, 100));
    CHECK_FALSE(IsChunkAlignedTupleRange({100}, {0}, 0, 100));
    CHECK_FALSE(IsChunkAlignedTupleRange({10, 10}, {10}, 0, 100));
  }

  SECTION("A range past the last tuple throws")
  {
    CHECK_THROWS_AS(IsChunkAlignedTupleRange(rowBand, rowBandChunk, 200, 41), std::out_of_range);
    CHECK_THROWS_AS(ComputeNextChunkAlignedPiece(rowBand, rowBandChunk, 241, 0, 10), std::out_of_range);
  }
}

TEST_CASE("ChunkAlignedTransfer computes the nominal aligned unit", "[simplnx][ChunkAlignedTransfer]")
{
  CHECK(ComputeNominalChunkAlignedUnitTuples({3, 10, 8}, {1, 4, 8}) == 32);
  CHECK(ComputeNominalChunkAlignedUnitTuples({10, 4, 6}, {4, 4, 6}) == 96);
  CHECK(ComputeNominalChunkAlignedUnitTuples({2, 128, 256}, {1, 64, 64}) == usize{64} * 256);
  CHECK(ComputeNominalChunkAlignedUnitTuples({3, 4}, {1, 1}) == 1);
  CHECK(ComputeNominalChunkAlignedUnitTuples({1, 4, 6}, {8, 2, 6}) == 12); // a one-slice dataset clamps dimension 0 to 1
  CHECK(ComputeNominalChunkAlignedUnitTuples({10, 20}, {16, 64}) == 200);
  CHECK(ComputeNominalChunkAlignedUnitTuples({1000}, {256}) == 256);
  CHECK(ComputeNominalChunkAlignedUnitTuples({100}, {}) == 0);
  CHECK(ComputeNominalChunkAlignedUnitTuples({100}, {0}) == 0);
  CHECK(ComputeNominalChunkAlignedUnitTuples({0, 5}, {1, 5}) == 0);
}

TEST_CASE("ChunkAlignedTransfer splits ranges into chunk-aligned pieces", "[simplnx][ChunkAlignedTransfer]")
{
  SECTION("Row-band grid {1, r, X}")
  {
    const ShapeType tupleShape{3, 10, 8};
    const ShapeType chunkShape{1, 4, 8};
    CHECK(Plan(tupleShape, chunkShape, 0, 240, 1000) == PiecesType{{0, 240, true}});
    // With room for six rows, the last two-row band of each slice joins the band before it and ends at the dataset end.
    CHECK(Plan(tupleShape, chunkShape, 0, 240, 50) == PiecesType{{0, 32, true}, {32, 48, true}, {80, 32, true}, {112, 48, true}, {160, 32, true}, {192, 48, true}});
    CHECK(Plan(tupleShape, chunkShape, 0, 240, 40) ==
          PiecesType{{0, 32, true}, {32, 32, true}, {64, 16, true}, {80, 32, true}, {112, 32, true}, {144, 16, true}, {160, 32, true}, {192, 32, true}, {224, 16, true}});
  }

  SECTION("Offsets and partial edge chunks")
  {
    const ShapeType tupleShape{3, 10, 8};
    const ShapeType chunkShape{1, 4, 8};
    // The unaligned head ends at the next band boundary; the tail is shorter than a band.
    CHECK(Plan(tupleShape, chunkShape, 5, 100, 1000) == PiecesType{{5, 27, false}, {32, 48, true}, {80, 25, false}});
    CHECK(Plan(tupleShape, chunkShape, 5, 100, 40) == PiecesType{{5, 27, false}, {32, 32, true}, {64, 16, true}, {80, 25, false}});
  }

  SECTION("Multi-slice grid {k, Y, X}")
  {
    const ShapeType tupleShape{10, 4, 6};
    const ShapeType chunkShape{4, 4, 6};
    CHECK(Plan(tupleShape, chunkShape, 0, 240, 1000) == PiecesType{{0, 240, true}});
    // The last chunk holds two slices and ends at the dataset end.
    CHECK(Plan(tupleShape, chunkShape, 0, 240, 200) == PiecesType{{0, 192, true}, {192, 48, true}});
    CHECK(Plan(tupleShape, chunkShape, 30, 170, 1000) == PiecesType{{30, 66, false}, {96, 96, true}, {192, 8, false}});
  }

  SECTION("Chunks narrower than the rows {1, 64, 64} give aligned 64-row pieces")
  {
    const ShapeType tupleShape{2, 128, 256};
    const ShapeType chunkShape{1, 64, 64};
    CHECK(Plan(tupleShape, chunkShape, 0, 65536, usize{100} * 256) == PiecesType{{0, 16384, true}, {16384, 16384, true}, {32768, 16384, true}, {49152, 16384, true}});
    CHECK(Plan(tupleShape, chunkShape, 0, 65536, 1 << 20) == PiecesType{{0, 65536, true}});
  }

  SECTION("Single-tuple pieces")
  {
    CHECK(Plan({3, 4}, {1, 1}, 5, 1, 1) == PiecesType{{5, 1, true}});
    CHECK(Plan({3, 4}, {1, 1}, 5, 3, 1) == PiecesType{{5, 1, true}, {6, 1, true}, {7, 1, true}});
    CHECK(Plan({3, 5}, {1, 2}, 4, 1, 1) == PiecesType{{4, 1, true}});
    CHECK(Plan({3, 5}, {1, 2}, 2, 1, 1) == PiecesType{{2, 1, false}});
    // A zero cap is used as one tuple.
    CHECK(Plan({3, 4}, {1, 1}, 0, 2, 0) == PiecesType{{0, 1, true}, {1, 1, true}});
  }

  SECTION("1D and 2D shapes")
  {
    CHECK(Plan({1000}, {256}, 0, 1000, 5000) == PiecesType{{0, 1000, true}});
    CHECK(Plan({1000}, {256}, 100, 700, 1000) == PiecesType{{100, 156, false}, {256, 512, true}, {768, 32, false}});
    CHECK(Plan({10, 20}, {3, 20}, 0, 200, 70) == PiecesType{{0, 60, true}, {60, 60, true}, {120, 60, true}, {180, 20, true}});
    CHECK(Plan({4, 20}, {1, 8}, 0, 40, 10) == PiecesType{{0, 8, true}, {8, 8, true}, {16, 4, true}, {20, 8, true}, {28, 8, true}, {36, 4, true}});
  }

  SECTION("A count smaller than one aligned unit")
  {
    CHECK(Plan({10, 4, 6}, {4, 4, 6}, 0, 30, 1000) == PiecesType{{0, 30, false}});
    CHECK(Plan({1000}, {256}, 256, 100, 1000) == PiecesType{{256, 100, false}});
  }

  SECTION("An aligned unit larger than the cap is split into capped unaligned pieces")
  {
    // One aligned unit is 96 tuples; the cap is 50. Unaligned pieces stop at the unit boundaries. The edge chunk fits.
    CHECK(Plan({10, 4, 6}, {4, 4, 6}, 0, 240, 50) == PiecesType{{0, 50, false}, {50, 46, false}, {96, 50, false}, {146, 46, false}, {192, 48, true}});
    // A {64, 64, 64} grid whose smallest aligned unit is 64 whole slices.
    const PiecesType pieces = Plan({128, 128, 128}, {64, 64, 64}, 0, usize{128} * 128 * 128, 1 << 18);
    CHECK(pieces.size() == 8);
    for(const ChunkAlignedPiece& piece : pieces)
    {
      CHECK_FALSE(piece.is_chunk_aligned);
      CHECK(piece.tuple_count == (1 << 18));
    }
  }

  SECTION("An invalid grid gives capped unaligned pieces")
  {
    CHECK(Plan({100}, {}, 0, 100, 30) == PiecesType{{0, 30, false}, {30, 30, false}, {60, 30, false}, {90, 10, false}});
    CHECK(Plan({100}, {0}, 10, 20, 30) == PiecesType{{10, 20, false}});
  }

  SECTION("An empty range gives no pieces")
  {
    CHECK(Plan({100}, {10}, 100, 0, 30).empty());
    CHECK(ComputeNextChunkAlignedPiece({100}, {10}, 40, 0, 30) == 0);
  }
}

TEST_CASE("ChunkAlignedTransfer ends an unaligned piece within the dataset near the usize limit", "[simplnx][ChunkAlignedTransfer]")
{
  // These shapes hold more tuples than memory can, but planning a piece allocates no data. In both, the start lies in
  // the last chunk, so the next chunk boundary is at or past the dataset end.
  constexpr usize k_Max = std::numeric_limits<usize>::max();
  constexpr usize k_Half = usize{1} << 63;
  constexpr usize k_Quarter = usize{1} << 62;

  SECTION("The next boundary past the dataset end does not wrap")
  {
    // The next multiple of the chunk extent, 2^64, wraps to 0 without the clamp.
    CHECK(Plan({k_Max}, {k_Half}, k_Half + 1, 1, 1) == PiecesType{{k_Half + 1, 1, false}});
    const usize toEnd = k_Max - k_Half - 1;
    CHECK(Plan({k_Max}, {k_Half}, k_Half + 1, toEnd, toEnd) == PiecesType{{k_Half + 1, toEnd, false}});
  }

  SECTION("A boundary exactly at the dataset end")
  {
    // Three chunks of 2^62 tuples. From inside the last chunk, the next boundary is the dataset end.
    const usize toEnd = k_Quarter - 1;
    CHECK(Plan({3 * k_Quarter}, {k_Quarter}, k_Half + 1, toEnd, toEnd) == PiecesType{{k_Half + 1, toEnd, false}});
    CHECK(Plan({3 * k_Quarter}, {k_Quarter}, k_Half + 1, toEnd, toEnd - 1) == PiecesType{{k_Half + 1, toEnd - 1, false}, {3 * k_Quarter - 1, 1, false}});
  }
}
