#include "WriteDREAM3D.hpp"

#include "simplnx/Common/Result.hpp"
#include "simplnx/Common/Types.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/DataStructure/IO/HDF5/DataStructureWriter.hpp"
#include "simplnx/Pipeline/Pipeline.hpp"
#include "simplnx/Pipeline/PipelineFilter.hpp"
#include "simplnx/Utilities/Parsing/DREAM3D/Dream3dIO.hpp"

using namespace nx::core;

namespace
{
constexpr int32 k_FailedFindPipelineError = -15;
} // namespace

// -----------------------------------------------------------------------------
WriteDREAM3D::WriteDREAM3D(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, WriteDREAM3DInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
Result<> WriteDREAM3D::operator()()
{
  Pipeline pipeline;

  if(m_InputValues->pipeline_node != nullptr)
  {
    auto pipelinePtr = m_InputValues->pipeline_node->getPrecedingPipeline();
    if(pipelinePtr == nullptr)
    {
      return MakeErrorResult(k_FailedFindPipelineError, "Failed to retrieve pipeline.");
    }

    pipeline = *pipelinePtr;
  }

  nx::core::hdf5::DataStructureWriter::WriteOptions writeOptions;
  writeOptions.compression_level = m_InputValues->use_compression ? m_InputValues->compression_level : 0;
  // The writer stages both files and replaces the existing ones only after the writes succeed and the filter was not
  // cancelled.
  return dream3d::WriteFile(m_InputValues->export_file_path, m_DataStructure, pipeline, m_InputValues->write_xdmf_file, writeOptions, &m_ShouldCancel);
}
