//
// Reference host: the whole integration in about 70 lines. Copy this into your
// own SKSE plugin, keep your own field, and delete the parts you already have.
//
// This file is not part of the SimpleIME build. It shows the shape only.
//
#include "SimpleIMEContract.h" // from include/sdk

#include <Windows.h>

#include <cstddef>
#include <cstdint>

namespace
{
const SimpleIMEHostApi *s_api        = nullptr;
std::uint32_t           s_token      = 0;
char                    s_field[256] = {};
std::size_t             s_length     = 0;

// 1. SimpleIME calls this on the game thread with the confirmed text. UTF-16,
//    not NUL-terminated; you own the field, so insert it yourself.
void OnCommit(void *, const wchar_t *text, const std::uint32_t length)
{
    for (std::uint32_t i = 0; i < length && s_length + 1 < sizeof(s_field); ++i)
    {
        // ASCII hosts can narrow; real UI code would keep UTF-8 or UTF-16.
        s_field[s_length++] = text[i] < 0x80 ? static_cast<char>(text[i]) : 63;
    }
    s_field[s_length] = 0;
}

// 2. Resolve once, lazily. NULL when SimpleIME is not installed, in which case
//    everything below is a no-op.
void EnsureAttached()
{
    if (s_api != nullptr || s_token != 0)
    {
        return;
    }
    s_api = SimpleIMEHost_Load();
    if (s_api == nullptr)
    {
        return;
    }
    SimpleIMEHostDesc desc{};
    desc.structSize           = static_cast<std::uint32_t>(sizeof(desc));
    desc.apiVersion           = SIMPLEIME_INPUT_HOST_API_VERSION;
    desc.moduleName           = "MyUi.dll";
    desc.caps                 = SIMPLEIME_HOST_CAP_ACCEPTS_COMMIT;
    desc.callbacks.structSize = static_cast<std::uint32_t>(sizeof(desc.callbacks));
    desc.callbacks.commit     = &OnCommit;
    s_token                   = s_api->attach(&desc);
}

// 3. Call every frame your UI renders, and once when the field loses focus.
//    wantTextInput is the host own question: is a text field focused.
void Frame(const bool wantTextInput)
{
    EnsureAttached();
    if (s_api == nullptr || s_token == 0)
    {
        return;
    }
    // caretX / caretY when you can report the insertion point in screen pixels.
    s_api->tick(s_token, wantTextInput ? 1 : 0, 0, 0);
}

// 4. Before your DLL unloads.
void Shutdown()
{
    if (s_api != nullptr && s_token != 0)
    {
        s_api->detach(s_token);
        s_token = 0;
    }
}
} // namespace
