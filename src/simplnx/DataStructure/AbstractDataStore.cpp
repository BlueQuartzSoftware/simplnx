#include "AbstractDataStore.hpp"

namespace nx::core
{
// Keep this list the same as the extern template list in AbstractDataStore.hpp. MSVC is excluded on purpose: the header
// declares no extern template there, so no MSVC consumer would import these exports.
#if !defined(_MSC_VER)
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<int8>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<uint8>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<int16>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<uint16>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<int32>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<uint32>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<int64>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<uint64>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<float32>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<float64>;
template class SIMPLNX_TEMPLATE_EXPORT AbstractDataStore<bool>;
#endif
} // namespace nx::core
