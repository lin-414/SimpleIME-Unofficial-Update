# Reference host

HostExample.cpp is the complete integration, in the shape a mod would write it.
It is not compiled here (it needs an SKSE plugin target of its own); it exists so
the four steps in ../sdk/README.md have a concrete body.

## What it is not

* It is not an input method. Composition, candidates and mode memory stay in
  SimpleIME; the host only receives confirmed text.
* It is not a delivery pipeline. No character injection, no queue, no backspace
  compensation: contract v1 arrives once, on the game thread.

## Mapping it onto a Dear ImGui host

| Step | Your code |
| --- | --- |
| Resolve | SimpleIMEHost_Load() once, in an IMenu constructor or kPostPostLoad |
| Attach | api->attach(&desc) with SIMPLEIME_HOST_CAP_ACCEPTS_COMMIT |
| Tick | every frame: api->tick(token, ImGui::GetIO().WantTextInput ? 1 : 0, 0, 0) |
| Commit | ImGui::GetIO().AddInputCharacter(cp) per code point, or write your buffer |
| Caret | tick(..., caretX, caretY) with the field insertion point in screen pixels, plus SIMPLEIME_HOST_CAP_PROVIDES_CARET |
| Detach | once, before unload |

## Mapping it onto a CEF or Ultralight host

Same shape: commit becomes a page-side insertText call over the framework
JavaScript channel, and tick reports the focused element rectangle. The contract
does not care which renderer produced the field.

## Verifying without a game

A Debug build of SimpleIME reads the environment variable SIMPLEIME_MOCK_HOST.
Set it to 1, launch the game, and the log shows

~~~text
InputHost attached: module=SimpleIME.dll caps=0x1 token=1
MockHost: commit received, 1 unit(s): <your text>
~~~

which is the same chain a real host drives. Set it to 0 to attach without focus
(the router then declines and falls through to the engine paths).
