#include "EmptyDataStore.hpp"

namespace nx::core
{
// Keep this list the same as the extern template list in EmptyDataStore.hpp. MSVC is excluded on purpose: the header
// declares no extern template there, so no MSVC consumer would import these exports.
#if !defined(_MSC_VER)
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<int8>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<uint8>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<int16>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<uint16>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<int32>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<uint32>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<int64>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<uint64>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<float32>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<float64>;
template class SIMPLNX_TEMPLATE_EXPORT EmptyDataStore<bool>;
#endif
} // namespace nx::core
