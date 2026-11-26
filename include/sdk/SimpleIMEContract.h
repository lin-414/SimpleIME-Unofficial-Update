//
// SimpleIME InputHost contract — version 1
//
// This header is the ENTIRE SDK a mod needs to receive IME input for a text
// field it draws itself. It is plain C, has no dependency beyond <stdint.h> and
// <wchar.h> in the contract section, and is safe to copy into another project.
//
// Why a function table instead of window properties
// -------------------------------------------------
// Window properties work for SimpleIME -> host state (the tail of this header
// keeps reading them), but they are a poor fit for host -> SimpleIME
// declarations: EnumPropsExW reports an atom property by its MAKEINTATOM value,
// not by a string, so "find every SimpleIME.Host.* property" cannot be done
// reliably from the other side. An exported function table is synchronous,
// order-independent, and lets SimpleIME own the registry (lifetime, conflict
// reporting, and the lease work that follows).
//
// Contract rules
// --------------
//  * Call SimpleIMEHost_Load() once during kPostPostLoad (or later, e.g. in an
//    IMenu constructor). It returns NULL when SimpleIME is not installed, and
//    every step below is then skippable: no side effects, no errors.
//  * Attach with your module name, your capabilities and a commit callback.
//    You keep the returned token.
//  * Call Tick every frame you draw while a text field is focused (focused=1),
//    and on focus loss (focused=0). SimpleIME expires a host that stops ticking,
//    so a UI that closes before Detach cannot leave a dangling callback.
//  * SimpleIME calls your commit() with UTF-16 text after a composition is
//    confirmed. Insert it into your field yourself: you own the field, SimpleIME
//    only decides when text exists.
//  * Detach before your DLL unloads. SimpleIME also verifies the module is still
//    loaded before calling back, but Detach is the supported path.
//
// Editorial note on echoes: while SimpleIME owns the keyboard it neutralizes the
// engine's own DirectInput CharEvents, so a host that reads RE::InputEvents
// receives only committed text — do not delete characters before inserting.
//
#ifndef SIMPLEIME_INPUT_HOST_CONTRACT_H
#define SIMPLEIME_INPUT_HOST_CONTRACT_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define SIMPLEIME_CEXTERN extern "C"
#else
#define SIMPLEIME_CEXTERN
#endif

/// Contract revision implemented by this header. SimpleIME_GetInputHostApi
/// returns NULL for a requested version it does not implement; always request
/// SIMPLEIME_INPUT_HOST_API_VERSION and check the returned apiVersion.
#define SIMPLEIME_INPUT_HOST_API_VERSION 1u

/// The IME will call commit(). Without it there is nothing to deliver text to,
/// so Attach rejects a host that sets it and omits the callback.
#define SIMPLEIME_HOST_CAP_ACCEPTS_COMMIT (1u << 0)
/// The host itself discards the raw keystrokes that arrive during a composition.
/// Declare it if your input path reads the physical keyboard directly, so
/// SimpleIME knows it must not compensate for leaked preedit on your behalf.
#define SIMPLEIME_HOST_CAP_DROPS_PREEDIT (1u << 1)
/// The host reads its text from the engine's input queue (RE::InputEvent /
/// BSInputEventQueue) rather than from Scaleform char events. Diagnostics only
/// since the echo arbitration landed; kept so a report can say which path a
/// surface takes.
#define SIMPLEIME_HOST_CAP_ENGINE_QUEUE (1u << 2)
/// The host can report a caret rectangle through Tick(). SimpleIME anchors its
/// candidate window to it instead of guessing from the cursor.
#define SIMPLEIME_HOST_CAP_PROVIDES_CARET (1u << 3)
/// The host calls ControlMap::AllowTextInput itself to lease the engine text-entry
/// counter, and its calls may not be balanced. Declaring this tells SimpleIME that
/// a count which outlives the host is the host own business, not a leak to heal:
/// the healer otherwise zeroes it and the host (which only claims once, on field
/// focus) can never type again until the field is re-opened. Only declare it if
/// the host really claimed the count — a false declaration suppresses the heal for
/// every unowned count that appears afterwards.
#define SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY (1u << 4)

typedef struct SimpleIMEHostCallbacks
{
    /// sizeof(SimpleIMEHostCallbacks) as compiled by the host.
    uint32_t structSize;
    /// Opaque pointer handed back to every callback.
    void *user;
    /// Committed text, UTF-16, not NUL-terminated (length is authoritative).
    /// Called on the render thread that called Tick().
    void (*commit)(void *user, const wchar_t *text, uint32_t length);
    /// Optional: focused != 0 when a text field of this host gained focus.
    void (*focusChanged)(void *user, int32_t focused);
} SimpleIMEHostCallbacks;

typedef struct SimpleIMEHostDesc
{
    /// sizeof(SimpleIMEHostDesc) as compiled by the host. SimpleIME rejects a
    /// smaller struct and ignores fields past the size it knows.
    uint32_t structSize;
    /// Must equal SIMPLEIME_INPUT_HOST_API_VERSION.
    uint32_t apiVersion;
    /// Stable identity, usually the module file name ("MyUi.dll"). Used in logs
    /// and conflict reports; the string must outlive the attachment.
    const char *moduleName;
    /// SIMPLEIME_HOST_CAP_* bits.
    uint32_t caps;
    SimpleIMEHostCallbacks callbacks;
} SimpleIMEHostDesc;

typedef struct SimpleIMEHostApi
{
    uint32_t structSize;
    uint32_t apiVersion;
    /// >0 token on success, 0 on refusal (unsupported version, table full,
    /// missing commit callback, SimpleIME disabled).
    uint32_t (*attach)(const SimpleIMEHostDesc *desc);
    void (*detach)(uint32_t token);
    /// Announce the host's focus state and (optionally) caret rectangle in
    /// screen pixels. Call every frame while focused; a host silent for 500 ms
    /// is treated as gone. caretX/caretY may be 0 when unknown.
    void (*tick)(uint32_t token, int32_t focused, int32_t caretX, int32_t caretY);
    /// Update the declared capabilities after Attach (e.g. a field that only
    /// now can provide a caret).
    void (*refresh)(uint32_t token, uint32_t caps);
} SimpleIMEHostApi;

/// Resolve the API table from the loaded SimpleIME plugin. Returns NULL when
/// SimpleIME is absent or older than requestedVersion.
/// Safe to call from any thread; do it once and cache the pointer.
SIMPLEIME_CEXTERN const SimpleIMEHostApi *SimpleIME_GetInputHostApi(uint32_t requestedVersion);

// ---------------------------------------------------------------------------
// Host-side helper. Needs <windows.h>; define SIMPLEIME_HOST_NO_WIN32 to skip.
// ---------------------------------------------------------------------------
#ifndef SIMPLEIME_HOST_NO_WIN32
#include <windows.h>

typedef const SimpleIMEHostApi *(__cdecl *SimpleIMEHostGetApiFn)(uint32_t);

/// GetModuleHandleW + GetProcAddress, validated. Returns NULL when SimpleIME is
/// not loaded (the normal case for players who do not use it) or when its API
/// version is older than this header.
static __inline const SimpleIMEHostApi *SimpleIMEHost_Load(void)
{
    HMODULE module = GetModuleHandleW(L"SimpleIME.dll");
    if (module == NULL)
    {
        return NULL;
    }
    SimpleIMEHostGetApiFn get =
        (SimpleIMEHostGetApiFn)(void (*)(void))GetProcAddress(module, "SimpleIME_GetInputHostApi");
    if (get == NULL)
    {
        return NULL;
    }
    const SimpleIMEHostApi *api = get(SIMPLEIME_INPUT_HOST_API_VERSION);
    if (api == NULL || api->apiVersion < SIMPLEIME_INPUT_HOST_API_VERSION ||
        api->structSize < (uint32_t)(offsetof(SimpleIMEHostApi, refresh) + sizeof(api->refresh)))
    {
        // structSize is allowed to be larger (a newer SimpleIME), never smaller
        // than the fields this header dereferences.
        return NULL;
    }
    return api;
}
#endif // SIMPLEIME_HOST_NO_WIN32
#endif // SIMPLEIME_INPUT_HOST_CONTRACT_H
