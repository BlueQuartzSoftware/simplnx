#include "RotateEulerRefFrame.hpp"

#include "OrientationAnalysis/utilities/OrientationUtilities.hpp"

#include "simplnx/Common/Array.hpp"
#include "simplnx/Common/Numbers.hpp"
#include "simplnx/DataStructure/DataArray.hpp"

#include <EbsdLib/Orientation/AxisAngle.hpp>
#include <EbsdLib/Orientation/OrientationFwd.hpp>
#include <EbsdLib/Orientation/OrientationMatrix.hpp>

#include <cmath>
#include <limits>

using namespace nx::core;

RotateEulerRefFrame::RotateEulerRefFrame(DataStructure& dataStructure, const IFilter::MessageHandler& mesgHandler, const std::atomic_bool& shouldCancel, RotateEulerRefFrameInputValues* inputValues)
: m_DataStructure(dataStructure)
, m_MessageHandler(mesgHandler)
, m_Throttle(m_MessageHandler)
, m_ShouldCancel(shouldCancel)
, m_InputValues(inputValues)
{
}

RotateEulerRefFrame::~RotateEulerRefFrame() noexcept = default;

Result<> RotateEulerRefFrame::operator()()
{
  if(m_ShouldCancel)
  {
    return {};
  }

  auto& eulerAngles = m_DataStructure.getDataRefAs<Float32ArrayType>(m_InputValues->euler_angle_data_path);
  auto& eulerStore = eulerAngles.getDataStoreRef();
  auto totalTuplesResult = ResolveTupleCount(eulerAngles.getNumberOfTuples(), eulerAngles.getName());
  if(totalTuplesResult.invalid())
  {
    return ConvertResult(std::move(totalTuplesResult));
  }
  const usize totalTuples = totalTuplesResult.value();
  m_Throttle.reset(totalTuples, "Rotating Euler reference frame");

  FloatVec3Type axis = {m_InputValues->rotation_axis[0], m_InputValues->rotation_axis[1], m_InputValues->rotation_axis[2]};
  const float32 axisMagnitude = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
  if(axisMagnitude < std::numeric_limits<float32>::epsilon())
  {
    return MakeErrorResult(-67050, "The rotation axis has zero length; a rotation axis must be a non-zero vector.");
  }
  axis = axis.normalize();
  const float32 angle = m_InputValues->rotation_axis[3];

  ebsdlib::OrientationMatrixDType omRot = ebsdlib::AxisAngleDType(axis[0], axis[1], axis[2], angle * nx::core::numbers::k_Pi / 180.0).toOrientationMatrix();
  orientation_utilities::Matrix3dRType rotMat = omRot.toEigenGMatrix();

  // Reuse one bounded page for the in-place read-modify-write traversal.
  constexpr usize k_ChunkTuples = 65536;
  std::vector<float32> buf(k_ChunkTuples * 3);

  for(usize startTup = 0; startTup < totalTuples; startTup += k_ChunkTuples)
  {
    if(m_ShouldCancel)
    {
      return {};
    }
    const usize count = std::min(k_ChunkTuples, totalTuples - startTup);
    if(auto readResult = eulerStore.copyIntoBuffer(startTup * 3, nonstd::span<float32>(buf.data(), count * 3)); readResult.invalid())
    {
      return readResult;
    }

    for(usize i = 0; i < count; i++)
    {
      ebsdlib::OrientationMatrixDType om = ebsdlib::EulerDType(buf[i * 3], buf[i * 3 + 1], buf[i * 3 + 2]).toOrientationMatrix();
      // Normalize columns to remove numerical drift before matrix-to-Euler conversion.
      orientation_utilities::Matrix3dRType gNew = (om * rotMat).colwise().normalized();
      ebsdlib::EulerDType eu = ebsdlib::OrientationMatrixDType(gNew.data()).toEuler();
      buf[i * 3] = static_cast<float32>(eu[0]);
      buf[i * 3 + 1] = static_cast<float32>(eu[1]);
      buf[i * 3 + 2] = static_cast<float32>(eu[2]);
    }

    if(auto writeResult = eulerStore.copyFromBuffer(startTup * 3, nonstd::span<const float32>(buf.data(), count * 3)); writeResult.invalid())
    {
      return writeResult;
    }
    sendThreadSafeProgressMessage(count);
  }

  return {};
}

bool RotateEulerRefFrame::shouldCancel() const
{
  return m_ShouldCancel;
}

void RotateEulerRefFrame::sendThreadSafeProgressMessage(usize counter)
{
  std::lock_guard<std::mutex> guard(m_ProgressMessageMutex);
  m_Throttle.incrementPercent(counter);
}
