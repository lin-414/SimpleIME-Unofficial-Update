# SimpleIME InputHost SDK (contract v1)

Everything a self-drawn text UI needs to receive IME input from SimpleIME.
One header, one exported function, no build-system integration.

    include/sdk/SimpleIMEContract.h   <- copy this into your project (plain C)

## What this solves

A mod that draws its own text field (Dear ImGui in a private context, a CEF or
Ultralight page, anything outside Scaleform) has no place for SimpleIME to write
into. Before this contract the only options were a per-frame guessing game or a
patch to SimpleIME itself. The contract inverts that: the host states where the
text goes, and SimpleIME delivers.

## Integration in four steps

1. Call `SimpleIMEHost_Load()` once, lazily (an `IMenu` constructor or
   `kPostPostLoad`). It returns `NULL` when SimpleIME is not installed; every
   step below is then skippable and has no side effects.

2. Keep the returned table. Do not cache a pointer into the DLL itself.

3. Attach when your UI can host a text field, and keep the token:

~~~c
static const SimpleIMEHostApi *s_api;
static uint32_t                s_token;
static char                    s_field[256];
static size_t                  s_length;

static void on_commit(void *user, const wchar_t *text, uint32_t length)
{
    (void)user;
    // UTF-16, not NUL-terminated. Append to the focused field yourself;
    // simple ASCII hosts can narrow it here.
    for (uint32_t i = 0; i < length && s_length + 1 < sizeof(s_field); ++i)
    {
        s_field[s_length++] = (text[i] < 0x80) ? (char)text[i] : '?';
    }
}

void attach(void)
{
    s_api = SimpleIMEHost_Load();
    if (s_api == NULL)
    {
        return;
    }
    SimpleIMEHostDesc desc = {0};
    desc.structSize = sizeof(desc);
    desc.apiVersion = SIMPLEIME_INPUT_HOST_API_VERSION;
    desc.moduleName = "MyUi.dll";
    desc.caps       = SIMPLEIME_HOST_CAP_ACCEPTS_COMMIT;
    desc.callbacks.structSize = sizeof(desc.callbacks);
    desc.callbacks.user       = NULL;
    desc.callbacks.commit     = on_commit;
    s_token = s_api->attach(&desc);
}
~~~

4. Tick every frame your UI draws, and once when the field loses focus:

~~~c
if (s_api != NULL && s_token != 0)
{
    const int focused = ImGui::GetIO().WantTextInput ? 1 : 0;
    s_api->tick(s_token, focused, 0, 0);
}
~~~

Call `s_api->detach(s_token)` before your DLL unloads.

## Capabilities

| Flag | Meaning |
| --- | --- |
| `SIMPLEIME_HOST_CAP_ACCEPTS_COMMIT` | The host has a commit callback and wants text. Required for delivery; `attach` rejects the pair without the callback. |
| `SIMPLEIME_HOST_CAP_DROPS_PREEDIT` | The host already discards raw keystrokes received during a composition. Declare it if your input path reads the physical keyboard itself. |
| `SIMPLEIME_HOST_CAP_ENGINE_QUEUE` | The host reads text from `RE::InputEvent` / `BSInputEventQueue` rather than Scaleform char events. Diagnostics only. |
| `SIMPLEIME_HOST_CAP_PROVIDES_CARET` | `tick` reports a caret rectangle in screen pixels, so the candidate window can anchor to your field. |
| `SIMPLEIME_HOST_CAP_OWNS_TEXT_ENTRY` | The host itself leases the engine text-entry counter through `ControlMap::AllowTextInput`, and its calls may be unbalanced. Declaring it keeps SimpleIME's leak healer from zeroing a count that outlives the host. Only declare it if the host really claimed the count. |

## What the host does NOT need to do

* **Do not delete characters before inserting.** While SimpleIME owns the
  keyboard it neutralizes the engine's own DirectInput character echoes at the
  dispatch hook, so committed text arrives once and preedit never reaches you.
  (Hosts that used to strip a leading pinyin letter or a stray space can drop
  that code; contract v1 is the first build where it is unnecessary.)
* **Do not implement an IME.** Composition, candidates, and mode memory stay in
  SimpleIME.
* **Do not poll SimpleIME for state.** The only pushed state is the commit
  callback and the optional focus notification.

## Versioning

`SimpleIME_GetInputHostApi` returns `NULL` for a revision it does not
implement; `attach` refuses a descriptor whose `apiVersion` differs from the
build it talks to. Fields are appended, never reordered: a newer host may pass a
larger `structSize` and a newer SimpleIME may pass a larger API table, and both
sides read only the prefix they know.

## Limits

* At most 8 hosts attached at once.
* A host silent for 500 ms is treated as gone; its slot can be reused.
* Callbacks run on the game thread. `commit` is delivered from the frame drain,
  not from the IME thread that queued it.
