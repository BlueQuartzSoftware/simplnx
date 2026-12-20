#pragma once

#include "simplnx/Common/Constants.hpp"
#include "simplnx/DataStructure/Geometry/IGeometry.hpp"
#include "simplnx/DataStructure/Geometry/TriangleGeom.hpp"

#include <cmath>

#include <Eigen/Dense>

#include <array>

namespace nx::core::intersection_utilities
{
inline constexpr float k_Epsilon = 1e-8;
inline constexpr uint32_t k_Width = 310;
inline constexpr uint32_t k_Height = 150;

/**
 *@brief Bilinear Interpolator implements function to execute a 2D interpolation
 */
using Vec3fType = nx::core::Vec3<float>;

inline float Deg2rad(float deg)
{
  return deg * nx::core::constants::k_PiOver180<float>;
}

inline float Clamp(float lo, float hi, float v)
{
  return std::max(lo, std::min(hi, v));
}

inline std::array<float, 6> GetBoundingBoxAtTri(nx::core::TriangleGeom& tri, size_t triId)
{
  nx::core::IGeometry::SharedTriListType& triList = tri.getFacesRef();
  // nx::core::IGeometry::SharedVertexList& vertList = tri.getVerticesRef();

  // nx::core::uint64* Tri = &triList[triId];
  std::array<nx::core::FloatVec3Type, 3> triCoords;
  tri.getFaceCoordinates(triId, triCoords);
  nx::core::FloatVec3Type vert1 = triCoords[0];
  nx::core::FloatVec3Type vert2 = triCoords[1];
  nx::core::FloatVec3Type vert3 = triCoords[2];
  // nx::core::float32* vert1 = &vertList[Tri[0] * 3];
  // nx::core::float32* vert2 = &vertList[Tri[1]*3+1];
  // nx::core::float32* vert3 = &vertList[Tri[2]*3+2];
  auto xMinMax = std::minmax({vert1[0], vert2[0], vert3[0]});
  auto yMinMax = std::minmax({vert1[1], vert2[1], vert3[1]});
  auto zMinMax = std::minmax({vert1[2], vert2[2], vert3[2]});
  return {xMinMax.first, yMinMax.first, zMinMax.first, xMinMax.second, yMinMax.second, zMinMax.second};
}

/**
 * @brief This version of the rayTriangleIntersect algorithm uses a more traditional algorithm to
 * determine if a point is inside a triangle. This version should be more computationally
 * efficient than the other version
 * @param rayOrigin
 * @param rayDirection
 * @param v0 First Vertex of Triangle
 * @param v1  Second Vertex of Triangle
 * @param v2  Third Vertex of Triangle
 * @param t t part of Barycentric Coord
 * @param u u part of Barycentric Coord
 * @param v v part of Barycentric Coord
 * @return
 */
inline bool RayTriangleIntersect(const Vec3fType& rayOrigin, const Vec3fType& rayDirection, const Vec3fType& v0, const Vec3fType& v1, const Vec3fType& v2, Vec3fType& barycentricCoord)
{
  // compute plane's normal
  Vec3fType v0v1 = v1 - v0;
  Vec3fType v0v2 = v2 - v0;
  // no need to normalize
  Vec3fType n = v0v1.cross(v0v2); // N
  float denom = n.dot(n);

  // Step 1: finding P

  // check if ray and plane are parallel ?
  float ndotRayDirection = n.dot(rayDirection);

  if(std::fabs(ndotRayDirection) < k_Epsilon) // almost 0
  {
    return false;
  } // they are parallel so they don't intersect !

  // compute d parameter using equation 2
  float d = -n.dot(v0);

  // compute t (equation 3)
  barycentricCoord[2] = -(n.dot(rayOrigin) + d) / ndotRayDirection;

  // check if the triangle is in behind the ray
  if(barycentricCoord[2] < 0)
  {
    return false;
  } // the triangle is behind

  // compute the intersection point using equation 1
  Vec3fType p = rayOrigin + (rayDirection * barycentricCoord[2]);

  // Step 2: inside-outside test
  Vec3fType c; // vector perpendicular to triangle's plane

  // edge 0
  Vec3fType edge0 = v1 - v0;
  Vec3fType vp0 = p - v0;
  c = edge0.cross(vp0);
  if(n.dot(c) < 0)
  {
    return false;
  } // P is on the right side

  // edge 1
  Vec3fType edge1 = v2 - v1;
  Vec3fType vp1 = p - v1;
  c = edge1.cross(vp1);
  barycentricCoord[0] = n.dot(c);
  if(barycentricCoord[0] < 0)
  {
    return false;
  } // P is on the right side

  // edge 2
  Vec3fType edge2 = v0 - v2;
  Vec3fType vp2 = p - v2;
  c = edge2.cross(vp2);
  barycentricCoord[1] = n.dot(c);
  if(barycentricCoord[1] < 0)
  {
    return false; // P is on the right side;
  }

  barycentricCoord[0] /= denom;
  barycentricCoord[1] /= denom;
  barycentricCoord[2] = 1 - barycentricCoord[0] - barycentricCoord[1];

  return true; // this ray hits the triangle
}

/* Adapted from https://github.com/erich666/jgt-code/blob/master/Volume_02/Number_1/Moller1997a/raytri.c */
/* code rewritten to do tests on the sign of the determinant */
/* the division is before the test of the sign of the det    */
/* and one CROSS has been moved out from the if-else if-else
 * @param rayOrigin
 * @param rayDirection
 * @param v0 First Vertex of Triangle
 * @param v1 Second Vertex of Triangle
 * @param v2 Third Vertex of Triangle
 * @param t part of Barycentric Coord
 * @param u part of Barycentric Coord
 * @param v part of Barycentric Coord
 * @return If the point is within the triangle
 */
inline bool RayTriangleIntersect2(const Vec3fType& orig, const Vec3fType& dir, const Vec3fType& vert0, const Vec3fType& vert1, const Vec3fType& vert2, Vec3fType& bcoord)
{
  Vec3fType edge1;
  Vec3fType edge2;
  Vec3fType tvec;
  Vec3fType pvec;
  Vec3fType qvec;
  double det = NAN;
  double invDet = NAN;

  /* find vectors for two edges sharing vert0 */
  edge1 = vert1 - vert0;
  edge2 = vert2 - vert0;

  /* begin calculating determinant - also used to calculate U parameter */
  pvec = dir.cross(edge2);

  /* if determinant is near zero, ray lies in plane of triangle */
  det = edge1.dot(pvec);

  /* calculate distance from vert0 to ray origin */
  tvec = orig - vert0;

  invDet = 1.0 / det;

  qvec = tvec.cross(edge1);

  if(det > k_Epsilon)
  {
    bcoord[0] = tvec.dot(pvec);
    if(bcoord[0] < 0.0 || bcoord[0] > det)
    {
      return false;
    }

    /* calculate V parameter and test bounds */
    // bcoord[1] = DOT(dir, qvec);
    bcoord[1] = dir.dot(qvec);
    if(bcoord[1] < 0.0 || bcoord[0] + bcoord[1] > det)
    {
      return false;
    }
  }
  else if(det < -k_Epsilon)
  {
    /* calculate U parameter and test bounds */
    bcoord[0] = tvec.dot(pvec);
    if(bcoord[0] > 0.0 || bcoord[0] < det)
    {
      return false;
    }

    /* calculate V parameter and test bounds */
    bcoord[1] = dir.dot(qvec);
    if(bcoord[1] > 0.0 || bcoord[0] + bcoord[1] < det)
    {
      return false;
    }
  }
  else
  {
    return false;
  } /* ray is parallel to the plane of the triangle */

  // float t = edge2.dotProduct(qvec) * inv_det;
  float u = static_cast<float32>(bcoord[0] * invDet);
  float v = static_cast<float32>(bcoord[1] * invDet);

  bcoord[0] = 1 - u - v;
  bcoord[1] = u;
  bcoord[2] = v;

  return true;
}

// These are values that are not associated with the direction of the ray
// Precalculating is only useful when calculating multiple rays (same origin/different directions) on the same triangle
template <typename T>
struct MTPointsCache
{
  using PointType = Eigen::Vector3<T>;

  // Ray origin
  PointType origin;

  // Triangle Vertices
  PointType point_a;
  PointType point_b;
  PointType point_c;

  // Specific edges
  // edge1 = pointB - pointA;
  PointType edge1;
  // edge2 = pointC - pointA;
  PointType edge2;

  // Pre-calculations
  // sDist = origin - pointA;
  PointType s_dist;
  // sCrossE1 = sDist.cross(edge1);
  PointType s_cross_e1;
};

// Eigen implementation of Moller-Trumbore intersection algorithm adapted to account for distance (Cached)
template <typename T>
std::optional<Eigen::Vector3<T>> MTIntersection(const Eigen::Vector3<T>& dirVec, const MTPointsCache<T>& cache)
{
  using PointTType = Eigen::Vector3<T>;
  constexpr T k_TypeEpsilon = std::numeric_limits<T>::epsilon();

  PointTType crossE2 = dirVec.cross(cache.edge2);
  T determinant = cache.edge1.dot(crossE2);

  if(determinant > -k_TypeEpsilon && determinant < k_TypeEpsilon)
  {
    // Ray is parallel to given triangle
    return {};
  }

  T invDet = 1.0 / determinant;
  T uCoff = invDet * cache.s_dist.dot(crossE2);

  // Allow ADL for efficient absolute value function
  using std::abs;
  if((uCoff < 0 && abs(uCoff) > k_TypeEpsilon) || (uCoff > 1 && abs(uCoff - 1.0) > k_TypeEpsilon))
  {
    // Ray intersects plane, but not triangle
    return {};
  }

  T vCoff = invDet * dirVec.dot(cache.s_cross_e1);

  if((vCoff < 0 && abs(vCoff) > k_TypeEpsilon) || (uCoff + vCoff > 1 && abs(uCoff + vCoff - 1.0) > k_TypeEpsilon))
  {
    // Ray intersects plane, but not triangle
    return {};
  }

  T tCoff = invDet * cache.edge2.dot(cache.s_cross_e1);

  if(tCoff > k_TypeEpsilon)
  {
    // Ray intersection
    return {cache.origin + dirVec * tCoff};
  }

  // line intersection not ray intersection
  return {};
}

// Eigen implementation of Moller-Trumbore intersection algorithm adapted to account for distance
template <typename T>
std::optional<Eigen::Vector3<T>> MTIntersection(const Eigen::Vector3<T>& origin, const Eigen::Vector3<T>& dirVec, const Eigen::Vector3<T>& pointA, const Eigen::Vector3<T>& pointB,
                                                const Eigen::Vector3<T>& pointC)
{
  using PointTType = Eigen::Vector3<T>;
  constexpr T k_TypeEpsilon = std::numeric_limits<T>::epsilon();

  PointTType edge1 = pointB - pointA;
  PointTType edge2 = pointC - pointA;

  PointTType crossE2 = dirVec.cross(edge2);
  T determinant = edge1.dot(crossE2);

  if(determinant > -k_TypeEpsilon && determinant < k_TypeEpsilon)
  {
    // Ray is parallel to given triangle
    return {};
  }

  PointTType sDist = origin - pointA;

  T invDet = 1.0 / determinant;
  T uCoff = invDet * sDist.dot(crossE2);

  // Allow ADL for efficient absolute value function
  using std::abs;
  if((uCoff < 0 && abs(uCoff) > k_TypeEpsilon) || (uCoff > 1 && abs(uCoff - 1.0) > k_TypeEpsilon))
  {
    // Ray intersects plane, but not triangle
    return {};
  }

  PointTType sCrossE1 = sDist.cross(edge1);

  T vCoff = invDet * dirVec.dot(sCrossE1);

  if((vCoff < 0 && abs(vCoff) > k_TypeEpsilon) || (uCoff + vCoff > 1 && abs(uCoff + vCoff - 1.0) > k_TypeEpsilon))
  {
    // Ray intersects plane, but not triangle
    return {};
  }

  T tCoff = invDet * edge2.dot(sCrossE1);

  if(tCoff > k_TypeEpsilon)
  {
    // Ray intersection
    return {origin + dirVec * tCoff};
  }

  // line intersection not ray intersection
  return {};
}

/**
 * @brief This function determines whether any point in a given rectangular prism falls within a sphere
 * @tparam T floating point number (algorithm is capable of working with other primitives, but restricted until use case arises)
 * @param sphereCenter The center of the sphere (XYZ)
 * @param radius The radius of the sphere
 * @param minBound The minimum point of the rectangular prism (XYZ)
 * @param maxBound The maximum point of the rectangular prism (XYZ)
 * @return bool returns true if sphere intersects rectangular prism
 */
template <std::floating_point T>
bool SphereIntersectsRectangularPrism(const std::array<T, 3>& sphereCenter, T radius, const std::array<T, 3>& minBound, const std::array<T, 3>& maxBound)
{
  /**
   * For this we are first going to determine the region the center falls in. Where
   * X is in the bounding box of the rectangle
   * E is somewhere outside the rectangle but falls within the unbounded planes of the parallel sides
   * C is somewhere outside the rectangle but falls within the unbounded planes of the adjacent sides
   *
   * This solution for 2D space is being expanded to 3D
   *
   * C | E | C
   * E | X | E
   * C | E | C
   *
   * Next we validate overlap with the radius. If
   * The center was in X we are done
   * The center was in C find if vertex/edge point falls within the sphere
   * The center was in E verify distance to face is less than the radius
   */

  // Check if center is outside lower bound
  bool outMinX = sphereCenter[0] < minBound[0];
  bool outMinY = sphereCenter[1] < minBound[1];
  bool outMinZ = sphereCenter[2] < minBound[2];

  // Check if center is outside upper bound
  bool outMaxX = sphereCenter[0] > maxBound[0];
  bool outMaxY = sphereCenter[1] > maxBound[1];
  bool outMaxZ = sphereCenter[2] > maxBound[2];

  if(outMinX || outMinY || outMinZ || outMaxX || outMaxY || outMaxZ)
  {
    float32 xPoint = NAN;
    float32 yPoint = NAN;
    float32 zPoint = NAN;
    if(outMinX && outMinY && outMinZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = minBound[0];
      yPoint = minBound[1];
      zPoint = minBound[2];
    }
    else if(outMaxX && outMinY && outMinZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = maxBound[0];
      yPoint = minBound[1];
      zPoint = minBound[2];
    }
    else if(outMinX && outMaxY && outMinZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = minBound[0];
      yPoint = maxBound[1];
      zPoint = minBound[2];
    }
    else if(outMinX && outMinY && outMaxZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = minBound[0];
      yPoint = minBound[1];
      zPoint = maxBound[2];
    }
    else if(outMaxX && outMaxY && outMaxZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = maxBound[0];
      yPoint = maxBound[1];
      zPoint = maxBound[2];
    }
    else if(outMinX && outMaxY && outMaxZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = minBound[0];
      yPoint = maxBound[1];
      zPoint = maxBound[2];
    }
    else if(outMaxX && outMinY && outMaxZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = maxBound[0];
      yPoint = minBound[1];
      zPoint = maxBound[2];
    }
    else if(outMaxX && outMaxY && outMinZ)
    {
      // Center is in C; Checking if point falls in sphere
      xPoint = maxBound[0];
      yPoint = maxBound[1];
      zPoint = minBound[2];
    }
    else
    {
      // Center is in E or F (Face); Checking if point falls in sphere via distance to nearest point in rect bounds
      bool inXBound = !outMinX && !outMaxX;
      bool inYBound = !outMinY && !outMaxY;
      bool inZBound = !outMinZ && !outMaxZ;

      if(inXBound)
      {
        xPoint = sphereCenter[0];
      }
      else
      {
        if(outMinX)
        {
          xPoint = minBound[0];
        }
        if(outMaxX)
        {
          xPoint = maxBound[0];
        }
      }
      if(inYBound)
      {
        yPoint = sphereCenter[1];
      }
      else
      {
        if(outMinY)
        {
          yPoint = minBound[1];
        }
        if(outMaxY)
        {
          yPoint = maxBound[1];
        }
      }
      if(inZBound)
      {
        zPoint = sphereCenter[2];
      }
      else
      {
        if(outMinZ)
        {
          zPoint = minBound[2];
        }
        if(outMaxZ)
        {
          zPoint = maxBound[2];
        }
      }
    }

    float32 xDiff = xPoint - sphereCenter[0];
    float32 yDiff = yPoint - sphereCenter[1];
    float32 zDiff = zPoint - sphereCenter[2];

    // Do not switch to pow() inlined is faster for square case for floating point num
    float32 tDiff = (xDiff * xDiff) + (yDiff * yDiff) + (zDiff * zDiff);

    if(tDiff > (radius * radius))
    {
      return false;
    }
  }
  // Center is in X or point is within the radius; Valid

  return true;
}

} // namespace nx::core::intersection_utilities
