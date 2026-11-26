// The only symbol SimpleIME exports besides SKSE's own entry point.
#include "hooks/HostRegistry.h"

#include "sdk/SimpleIMEContract.h"

extern "C" __declspec(dllexport) const SimpleIMEHostApi *__cdecl SimpleIME_GetInputHostApi(
    const std::uint32_t requestedVersion)
{
    return Hooks::HostRegistry::Api(requestedVersion);
}
