// Public-header self-containment probe: this TU includes exactly one IDAsset public header
// and then the dependency guard, which #errors if PRIVATE upstream headers leak in.
#include "IDAsset/Core/AssetHandle.hpp"

#include "idasset/idasset_header_probe_check.hpp"
