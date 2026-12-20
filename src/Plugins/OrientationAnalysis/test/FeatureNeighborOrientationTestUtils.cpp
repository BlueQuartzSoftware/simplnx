#include "FeatureNeighborOrientationTestUtils.hpp"

#include "simplnx/DataStructure/AttributeMatrix.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/UnitTest/UnitTestCommon.hpp"
#include "simplnx/Utilities/DataStoreUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <catch2/catch.hpp>

#include <algorithm>
#include <memory>
#include <vector>

namespace nx::core::unit_test::feature_neighbors
{
InputPaths::InputPaths(const DataPath& featureMatrix, const DataPath& ensembleMatrix)
: feature_phases(featureMatrix.createChildPath("FeaturePhases"))
, avg_quats(featureMatrix.createChildPath("AvgQuats"))
, neighbor_list(featureMatrix.createChildPath("NeighborList"))
, crystal_structures(ensembleMatrix.createChildPath("CrystalStructures"))
{
}

void InitializeFeatures(Int32ArrayType& phases, Float32ArrayType& quats, NeighborList<int32>& neighbors)
{
  const usize numFeatures = RequireTupleCount(phases.getNumberOfTuples());
  for(usize i = 0; i < numFeatures; ++i)
  {
    phases[i] = 0;
    quats[i * 4 + 0] = 0.0f;
    quats[i * 4 + 1] = 0.0f;
    quats[i * 4 + 2] = 0.0f;
    quats[i * 4 + 3] = 1.0f;
    neighbors.setList(static_cast<int32>(i), std::make_shared<std::vector<int32>>());
  }
}

void CreateChunkTailInputs(DataStructure& dataStructure, const InputPaths& paths, uint32 crystalStructure, const std::array<float32, 4>& lastFullChunkQuat, const std::array<float32, 4>& tailQuat)
{
  constexpr usize k_FeatureTuples = k_TailTuple + 1;
  const DataPath featureMatrixPath = paths.feature_phases.getParent();
  auto* dataGroupPtr = DataGroup::Create(dataStructure, featureMatrixPath.getParent().getTargetName());
  REQUIRE(dataGroupPtr != nullptr);
  auto* featureDataPtr = AttributeMatrix::Create(dataStructure, featureMatrixPath.getTargetName(), TupleShapeType({k_FeatureTuples}), dataGroupPtr->getId());
  auto* ensembleDataPtr = AttributeMatrix::Create(dataStructure, paths.crystal_structures.getParent().getTargetName(), TupleShapeType({2}), dataGroupPtr->getId());
  REQUIRE(featureDataPtr != nullptr);
  REQUIRE(ensembleDataPtr != nullptr);

  auto featurePhasesStore = data_store_utilities::CreateDataStore<int32>(dataStructure, paths.feature_phases, {k_FeatureTuples}, {1});
  auto avgQuatsStore = data_store_utilities::CreateDataStore<float32>(dataStructure, paths.avg_quats, {k_FeatureTuples}, {4});
  auto crystalStructuresStore = data_store_utilities::CreateDataStore<uint32>(dataStructure, paths.crystal_structures, {2}, {1});
  auto* featurePhasesPtr = Int32ArrayType::Create(dataStructure, paths.feature_phases.getTargetName(), featurePhasesStore, featureDataPtr->getId());
  auto* avgQuatsPtr = Float32ArrayType::Create(dataStructure, paths.avg_quats.getTargetName(), avgQuatsStore, featureDataPtr->getId());
  auto* neighborListPtr = NeighborList<int32>::Create(dataStructure, paths.neighbor_list.getTargetName(), {k_FeatureTuples}, featureDataPtr->getId());
  auto* crystalStructuresPtr = UInt32ArrayType::Create(dataStructure, paths.crystal_structures.getTargetName(), crystalStructuresStore, ensembleDataPtr->getId());
  REQUIRE(featurePhasesPtr != nullptr);
  REQUIRE(avgQuatsPtr != nullptr);
  REQUIRE(neighborListPtr != nullptr);
  REQUIRE(crystalStructuresPtr != nullptr);

  // Write the resident fixture buffers in blocks, including the partial final chunk.
  constexpr usize k_BlockTuples = 1024;
  std::array<int32, k_BlockTuples> phases{};
  phases.fill(1);
  std::array<float32, 4 * k_BlockTuples> quats{};
  for(usize i = 3; i < quats.size(); i += 4)
  {
    quats[i] = 1.0F;
  }
  for(usize start = 0; start < k_FeatureTuples; start += k_BlockTuples)
  {
    const usize count = std::min(k_BlockTuples, k_FeatureTuples - start);
    phases[0] = start == 0 ? 0 : 1;
    const auto phaseWrite = featurePhasesPtr->getDataStoreRef().copyFromBuffer(start, nonstd::span<const int32>(phases.data(), count));
    SIMPLNX_RESULT_REQUIRE_VALID(phaseWrite);
    const auto quatWrite = avgQuatsPtr->getDataStoreRef().copyFromBuffer(start * 4, nonstd::span<const float32>(quats.data(), count * 4));
    SIMPLNX_RESULT_REQUIRE_VALID(quatWrite);
  }
  const auto lastFullWrite = avgQuatsPtr->getDataStoreRef().copyFromBuffer(k_LastFullChunkTuple * 4, nonstd::span<const float32>(lastFullChunkQuat));
  SIMPLNX_RESULT_REQUIRE_VALID(lastFullWrite);
  const auto tailWrite = avgQuatsPtr->getDataStoreRef().copyFromBuffer(k_TailTuple * 4, nonstd::span<const float32>(tailQuat));
  SIMPLNX_RESULT_REQUIRE_VALID(tailWrite);
  const std::array<uint32, 2> crystalStructureValues = {ebsdlib::CrystalStructure::UnknownCrystalStructure, crystalStructure};
  auto crystalStructuresWriteResult = crystalStructuresPtr->getDataStoreRef().copyFromBuffer(0, nonstd::span<const uint32>(crystalStructureValues.data(), crystalStructureValues.size()));
  SIMPLNX_RESULT_REQUIRE_VALID(crystalStructuresWriteResult);

  neighborListPtr->setList(k_LastFullChunkTuple, std::vector<int32>{1});
  neighborListPtr->setList(k_TailTuple, std::vector<int32>{1});

  REQUIRE(featurePhasesPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  REQUIRE(avgQuatsPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
  const auto quaternionMetadata = avgQuatsPtr->getDataStoreRef().getRecoveryMetadata();
  REQUIRE(quaternionMetadata.at("OocChunkShape") == "65536");
  REQUIRE(crystalStructuresPtr->getDataStoreRef().getDataFormat() == "HDF5-OOC");
}
} // namespace nx::core::unit_test::feature_neighbors
