#include "EbsdToH5Ebsd.hpp"

#include "OrientationAnalysis/utilities/EbsdLibFileIdHandle.hpp"
#include "OrientationAnalysis/utilities/EbsdReaderUtilities.hpp"

#include "simplnx/Common/AtomicFile.hpp"
#include "simplnx/DataStructure/DataArray.hpp"
#include "simplnx/DataStructure/DataGroup.hpp"
#include "simplnx/Utilities/FilterUtilities.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5ErrorPrintingGuard.hpp"
#include "simplnx/Utilities/Parsing/HDF5/H5Support.hpp"
#include "simplnx/Utilities/PathUtilities.hpp"

#include <EbsdLib/Core/EbsdLibConstants.h>
#include <EbsdLib/IO/HKL/CtfFields.h>
#include <EbsdLib/IO/HKL/H5CtfImporter.h>
#include <EbsdLib/IO/TSL/AngFields.h>
#include <EbsdLib/IO/TSL/H5AngImporter.h>

#include <H5Support/H5Lite.h>
#include <H5Support/H5Utilities.h>

#include <algorithm>
#include <array>
#include <mutex>

using namespace nx::core;

// -----------------------------------------------------------------------------
EbsdToH5Ebsd::EbsdToH5Ebsd(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, EbsdToH5EbsdInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_InputValues(inputValues)
, m_ShouldCancel(shouldCancel)
, m_MessageHandler(mesgHandler)
{
}

// -----------------------------------------------------------------------------

// -----------------------------------------------------------------------------
const std::atomic_bool& EbsdToH5Ebsd::getCancel()
{
  return m_ShouldCancel;
}

// -----------------------------------------------------------------------------
Result<> EbsdToH5Ebsd::operator()()
{
  auto absPath = m_InputValues->output_path;
  if(!absPath.is_absolute())
  {
    try
    {
      absPath = fs::absolute(absPath);
    } catch(const std::filesystem::filesystem_error& error)
    {
      return MakeErrorResult(-15000,
                             fmt::format("EbsdToH5Ebsd::operator()() threw an error when creating absolute path from '{}'. Reported error is '{}'", m_InputValues->output_path.string(), error.what()));
    }
  }

  auto atomicFileResult = AtomicFile::Create(absPath);
  if(atomicFileResult.invalid())
  {
    return ConvertResult(std::move(atomicFileResult));
  }
  AtomicFile atomicFile = std::move(atomicFileResult.value());

  hdf5::EbsdLibFileIdHandle file;
  const auto closeFile = hdf5::MakeH5CloseGuard(file);
  {
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    file = hdf5::EbsdLibFileIdHandle{H5Support::H5Utilities::createFile(nx::core::file_utilities::PathToUtf8(atomicFile.tempFilePath()))};
    if(!file.isValid())
    {
      return MakeErrorResult(-99501, fmt::format("The output HDF5 file could not be created. Check permissions or if the file is in use by another program"));
    }
    const hid_t fileId = file.get();
    const hdf5::H5ErrorPrintingGuard printingGuard;

    herr_t err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::ZResolution, m_InputValues->z_spacing);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Z Spacing Scalar to the HDF5 File");
      return MakeErrorResult(-99502, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset<uint32>(fileId, ebsdlib::H5Ebsd::StackingOrder, static_cast<uint32>(m_InputValues->stacking_order));
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Stacking Order Scalar to the HDF5 File");
      return MakeErrorResult(-99503, ss);
    }

    err = H5Support::H5Lite::writeStringAttribute(fileId, ebsdlib::H5Ebsd::StackingOrder, "Name", ebsd_to_h5_ebsd_input_constants::k_StackingChoices[m_InputValues->stacking_order]);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Stacking Order Name Attribute to the HDF5 File");
      return MakeErrorResult(-99504, ss);
    }

    auto eulerTransformation = ebsd_to_h5_ebsd_input_constants::k_NoEulerTransform;
    auto sampleTransformation = ebsd_to_h5_ebsd_input_constants::k_NoSampleTransform;
    switch(m_InputValues->reference_frame)
    {
    case ebsd_to_h5_ebsd_input_constants::k_Edax:
      eulerTransformation = ebsd_to_h5_ebsd_input_constants::k_EdaxEulerTransform;
      sampleTransformation = ebsd_to_h5_ebsd_input_constants::k_EdaxSampleTransform;
      break;
    case ebsd_to_h5_ebsd_input_constants::k_Oxford:
      eulerTransformation = ebsd_to_h5_ebsd_input_constants::k_OxfordEulerTransform;
      sampleTransformation = ebsd_to_h5_ebsd_input_constants::k_OxfordSampleTransform;
      break;
    case ebsd_to_h5_ebsd_input_constants::k_Hedm:
      eulerTransformation = ebsd_to_h5_ebsd_input_constants::k_HedmEulerTransform;
      sampleTransformation = ebsd_to_h5_ebsd_input_constants::k_HedmSampleTransform;
      break;
    default:
      break;
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::SampleTransformationAngle, sampleTransformation[ebsd_to_h5_ebsd_input_constants::k_AngleIndex]);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Sample Transformation Angle to the HDF5 File");
      return MakeErrorResult(-99505, ss);
    }

    int32_t rank = 1;
    std::array<hsize_t, 3> dims = {3, 0, 0};
    err = H5Support::H5Lite::writePointerDataset<float>(fileId, ebsdlib::H5Ebsd::SampleTransformationAxis, rank, dims.data(), sampleTransformation.data());
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Sample Transformation Axis to the HDF5 File");
      return MakeErrorResult(-99506, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::EulerTransformationAngle, eulerTransformation[ebsd_to_h5_ebsd_input_constants::k_AngleIndex]);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Euler Transformation Angle to the HDF5 File");
      return MakeErrorResult(-99507, ss);
    }

    err = H5Support::H5Lite::writePointerDataset<float>(fileId, ebsdlib::H5Ebsd::EulerTransformationAxis, rank, dims.data(), eulerTransformation.data());
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Euler Transformation Axis to the HDF5 File");
      return MakeErrorResult(-99508, ss);
    }
  }

  {
    const hid_t fileId = file.get();
    // Now generate all the file names the user is asking for and populate the table
    std::vector<std::string> fileList = m_InputValues->input_file_list_info.generate();
    if(fileList.empty())
    {
      return MakeErrorResult(ebsd_to_h5_ebsd_input_constants::k_EmptyFileList,
                             fmt::format("Generated File List was empty. Parent path to files is '{}'", m_InputValues->input_file_list_info.input_path));
    }
    ebsdlib::EbsdImporter::Pointer fileImporter;

    int32 zStartIndex = m_InputValues->input_file_list_info.start_index;

    const auto writeManufacturer = [fileId](const std::string& manufacturer) {
      const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
      const hdf5::H5ErrorPrintingGuard printingGuard;
      return H5Support::H5Lite::writeStringDataset(fileId, ebsdlib::H5Ebsd::Manufacturer, manufacturer);
    };
    auto firstFilePath = fs::path(fileList[0]);
    const std::string ext = ebsd_reader_utilities::NormalizedExtension(firstFilePath);
    if(ext == "." + ebsdlib::Ang::FileExt)
    {
      if(writeManufacturer(ebsdlib::Ang::Manufacturer) < 0)
      {
        constexpr int32 k_AngManufacturerWriteFailed = -99509;
        return MakeErrorResult(k_AngManufacturerWriteFailed, fmt::format("Could not write the ANG manufacturer to '{}'.", absPath.string()));
      }
      fileImporter = ebsdlib::H5AngImporter::New();
    }
    else if(ext == "." + ebsdlib::Ctf::FileExt)
    {
      if(writeManufacturer(ebsdlib::Ctf::Manufacturer) < 0)
      {
        std::string ss = fmt::format("Could not write the Manufacturer Data to the HDF5 File");
        return MakeErrorResult(-99510, ss);
      }
      fileImporter = ebsdlib::H5CtfImporter::New();
      ebsdlib::CtfReader ctfReader;
      ctfReader.setFileName(fileList.front());
      const int32 err = ctfReader.readHeaderOnly();
      if(ctfReader.getZCells() > 1 && fileList.size() == 1)
      {
        zStartIndex = 0;
      }
      if(err < 0)
      {
        std::string ss = fmt::format("Error reading CTF file header");
        return MakeErrorResult(-99511, ss);
      }
    }
    else
    {
      std::string ss = fmt::format("The file extension was not detected correctly");
      return MakeErrorResult(-99512, ss);
    }

    std::vector<int32_t> indices;
    // Loop on Each EBSD File
    int64_t z = zStartIndex;
    int64_t xDim = 0;
    int64_t yDim = 0;
    float xRes = 0.0f;
    float yRes = 0.0f;
    /* There is a frailness about the z index and the file list. The programmer
     * using this code MUST ensure that the list of files that is sent into this
     * class is in the appropriate order to match up with the z index (slice index)
     * otherwise the import will have subtle errors. The programmer is urged NOT to
     * simply gather a list from the file system as those lists are sorted in such
     * a way that if the number of digits appearing in the filename are NOT the same
     * then the list will be wrong, ie, this example:
     *
     * slice_1.ang
     * slice_2.ang
     * ....
     * slice_10.ang
     *
     * Most, if not ALL C++ libraries when asked for that list will return the list
     * sorted like the following:
     *
     * slice_1.ang
     * slice_10.ang
     * slice_2.ang
     *
     * which is going to cause problems because the data is going to be placed
     * into the HDF5 file at the wrong index. YOU HAVE BEEN WARNED.
     */
    int64_t biggestXDim = 0;
    int64_t biggestYDim = 0;
    int32_t totalSlicesImported = 0;
    for(const auto& ebsdFName : fileList)
    {
      m_MessageHandler.sendInfoMessage(fmt::format("Converting File: '{}'", ebsdFName));

      int32 err = 0;
      {
        const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
        const hdf5::H5ErrorPrintingGuard printingGuard;
        err = fileImporter->importFile(fileId, z, ebsdFName);
      }
      if(err < 0)
      {
        return MakeErrorResult(err, std::string(fileImporter->getPipelineMessage()));
      }
      totalSlicesImported = totalSlicesImported + fileImporter->numberOfSlicesImported();

      fileImporter->getDims(xDim, yDim);
      fileImporter->getSpacing(xRes, yRes);
      biggestXDim = std::max(xDim, biggestXDim);
      biggestYDim = std::max(yDim, biggestYDim);

      indices.push_back(static_cast<int32_t>(z));
      ++z;
      if(getCancel())
      {
        return {};
      }
    }

    // Write Z index start, Z index end and Z Spacing to the HDF5 file
    const std::lock_guard<std::mutex> hdf5Lock(hdf5::support::ApiLock());
    const hdf5::H5ErrorPrintingGuard printingGuard;
    herr_t err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::ZStartIndex, zStartIndex);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Z Start Index Scalar to the HDF5 File");
      return MakeErrorResult(-99514, ss);
    }

    auto zEndIndex = zStartIndex + totalSlicesImported - 1;
    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::ZEndIndex, zEndIndex);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the Z End Index Scalar to the HDF5 File");
      return MakeErrorResult(-99515, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::XPoints, biggestXDim);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the XPoints Scalar to HDF5 file");
      return MakeErrorResult(-99516, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::YPoints, biggestYDim);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the YPoints Scalar to HDF5 file");
      return MakeErrorResult(-99517, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::XResolution, xRes);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the XResolution Scalar to HDF5 file");
      return MakeErrorResult(-99518, ss);
    }

    err = H5Support::H5Lite::writeScalarDataset(fileId, ebsdlib::H5Ebsd::YResolution, yRes);
    if(err < 0)
    {
      std::string ss = fmt::format("Could not write the YResolution Scalar to HDF5 file");
      return MakeErrorResult(-99519, ss);
    }

    if(!getCancel())
    {
      // Write an Index data set which contains all the z index values which
      // should help speed up the reading side of this file
      std::vector<hsize_t> dimsL = {static_cast<hsize_t>(indices.size())};
      err = H5Support::H5Lite::writeVectorDataset(fileId, std::string(ebsdlib::H5Ebsd::Index), dimsL, indices);
      if(err < 0)
      {
        std::string ss = fmt::format("Error writing index dataset to H5Ebsd");
        return MakeErrorResult(-99520, ss);
      }
    }

    if(file.close() < 0)
    {
      return MakeErrorResult(-99521, fmt::format("Cannot close the output HDF5 file '{}'.", absPath.string()));
    }
  }

  m_MessageHandler.sendMessage(IFilter::Message::Type::Info, fmt::format("Saving converted data to '{}'", m_InputValues->output_path.string()));
  if(m_ShouldCancel)
  {
    return MakeErrorResult(-1, "Filter cancelled");
  }
  Result<> commitResult = atomicFile.commit();
  if(commitResult.invalid())
  {
    return commitResult;
  }
  return {};
}
