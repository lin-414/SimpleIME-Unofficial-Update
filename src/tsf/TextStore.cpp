#include "tsf/TextStore.h"

#include "WCharUtils.h"
#include "core/State.h"
#include "imgui_internal.h"
#include "log.h"
#include "tsf/TsfSupport.h"
#include "utils/CharDeliveryLogic.h"
#include "ime/TipProfile.h"
#include "utils/CompositionScriptLogic.h"
#include "utils/Utils.h"

#include <InputScope.h>
#include "atlcomcli_shim.h"
#include <atomic>
#include <ctffunc.h>
#include <olectl.h>
#include <string>
#include <string_view>

namespace Tsf
{
using DirtyFlag = Ime::ITextService::DirtyFlag;

namespace
{
/// Apply the conversion-mode evidence a live Japanese composition's text
/// carries (see CompositionScriptLogic.h). Chinese is deliberately excluded: a
/// pinyin preedit is ASCII by construction, so ASCII there proves nothing about
/// the mode.
///
/// Before this, OnStartComposition asserted NATIVE unconditionally. Microsoft
/// IME composes 全角英数/半角英数 too, so every composition start in those modes
/// turned the display into NATIVE|FULLSHAPE — 「あ」 on the language bar while the
/// IME actually typed 「ａ」 — and no path ever took it back (in-game report,
/// 2026-10-17).
auto ApplyCompositionScriptEvidence(const TextService &service, const std::wstring_view text) -> void
{
    // A TIP that publishes its conversion mode makes the inference unnecessary —
    // and wrong, since it would overwrite the published value. Unknown TIPs keep
    // the language-based heuristic unchanged (see ime/TipProfileLogic.h).
    // Both gates, and the capability may only narrow the language gate — a
    // declared TIP used to bypass it entirely, which ran the ASCII-is-English
    // inference over a live pinyin composition (see
    // TipProfiles::ShouldInferFromComposition).
    const auto tip            = Ime::TipProfiles::Current();
    const bool languageAllows = Ime::CompositionScript::ShouldInferFromComposition(PRIMARYLANGID(service.GetInputLanguageId()));
    const bool infer          = Ime::TipProfiles::ShouldInferFromComposition(languageAllows, tip.known, tip.caps);
    if (!infer)
    {
        return;
    }
    const auto evidence = Ime::CompositionScript::EvidenceFor(Ime::CompositionScript::Classify(text));
    if (!evidence.decisive)
    {
        return;
    }
    auto       &state  = Ime::Core::State::GetInstance();
    const auto  before = state.GetConversionMode().RawValue();
    if (evidence.native)
    {
        // KanaOrHan only proves "not half-width alphanumeric" — it does NOT
        // prove the IME has switched to kana. In 全角英数 the composition
        // preview carries full-width romaji and conversion candidates are
        // kana, so a kana sighting used to add NATIVE on top of 0x8 and turn
        // the display into 0x9 (「Ａ」 → 「あ」) while the user was still
        // typing full-width alphanumerics (in-game report, 2026-10-17:
        // 「在英全角状态下输入时会错误的翻转成中全角」). A real kana switch is
        // published by the IME itself through UpdateConversionMode, so the
        // full-width-alphanumeric state is left untouched here.
        const auto &mode = state.GetConversionMode();
        if (!(mode.IsFullShape() && !mode.IsNative()))
        {
            state.AddConversionModeFlag(Ime::Core::State::ConversionMode::Flags::NATIVE);
            // KanaOrHan is full-width kana, and a Japanese IME's ひらがな state
            // is NATIVE|FULLSHAPE. Leaving FULLSHAPE out stamped 0x1, which
            // Google 日本語入力 does not treat as ひらがな: closing the console
            // there and reopening it brought back a mode that did not match what
            // the user had left (in-game report, 2026-10-18).
            if (!evidence.fullShapeKnown && (!tip.known || tip.caps.nativeFullShapeOnKana))
            {
                state.AddConversionModeFlag(Ime::Core::State::ConversionMode::Flags::FULLSHAPE);
            }
        }
    }
    else
    {
        state.ClearConversionModeFlag(Ime::Core::State::ConversionMode::Flags::NATIVE);
    }
    if (evidence.fullShapeKnown)
    {
        if (evidence.fullShape)
        {
            state.AddConversionModeFlag(Ime::Core::State::ConversionMode::Flags::FULLSHAPE);
        }
        else
        {
            state.ClearConversionModeFlag(Ime::Core::State::ConversionMode::Flags::FULLSHAPE);
        }
    }
    const auto after = state.GetConversionMode().RawValue();
    if (before != after)
    {
        logger::debug(
            "Composition script evidence (native={}, fullShapeKnown={}, fullShape={}) moved the conversion mode {:#x} -> {:#x}",
            evidence.native,
            evidence.fullShapeKnown,
            evidence.fullShape,
            before,
            after
        );
    }
}
} // namespace

auto TextStore::InitSinks() -> HRESULT
{
    // COM identity: the sink pointer handed to AdviseSink must be the SAME
    // address our QueryInterface(IID_IUnknown) returns (the ITextStoreACP base
    // at offset 0). The nested static_cast is the well-defined spelling of
    // that; the old reinterpret_cast relied on the base being first in the
    // object layout.
    auto                *pUnknownThis = static_cast<IUnknown *>(static_cast<ITextStoreACP *>(this));
    CComQIPtr<ITfSource> pSource(m_uiElementMgr);
    if (pSource != nullptr)
    {
        HRESULT hresult = pSource->AdviseSink(IID_ITfUIElementSink, pUnknownThis, &m_uiElementCookie);
        if (SUCCEEDED(hresult) && m_uiElementCookie != TF_INVALID_COOKIE)
        {
            pSource.Release();
            if (hresult = m_context.QueryInterface(&pSource); SUCCEEDED(hresult))
            {
                return pSource->AdviseSink(IID_ITfTextEditSink, pUnknownThis, &m_textEditCookie);
            }
        }
    }
    return E_FAIL;
}

auto TextStore::Initialize(ITfThreadMgr *threadMgr, const TfClientId &tfClientId) -> HRESULT
{
    _ATL_COM_BEGIN
    logger::debug("Initializing TextStore...");
    ATLENSURE_SUCCEEDED(threadMgr->QueryInterface(&m_threadMgr));
    ATLENSURE_SUCCEEDED(m_threadMgr->CreateDocumentMgr(&m_documentMgr));
    ATLENSURE_SUCCEEDED(m_documentMgr->CreateContext(tfClientId, 0, static_cast<ITextStoreACP *>(this), &m_context, &m_editCookie));
    ATLENSURE_SUCCEEDED(m_documentMgr->Push(m_context));
    ATLENSURE_SUCCEEDED(m_threadMgr.QueryInterface(&m_uiElementMgr));
    ATLENSURE_SUCCEEDED(InitSinks());
    return S_OK;
    _ATL_COM_END
}

auto TextStore::SetHWND(HWND hWnd) -> bool
{
    m_hWnd = hWnd;
    return true;
}

void TextStore::UnInitialize()
{
    if (m_threadMgr != nullptr)
    {
        CComPtr<ITfDocumentMgr> tempDocMgr;
        m_threadMgr->AssociateFocus(m_hWnd, m_pPrevDocMgr, &tempDocMgr);
        m_pPrevDocMgr.Release();

        if (m_documentMgr != nullptr)
        {
            m_documentMgr->Pop(0);
            m_documentMgr.Release();
        }

        CComPtr<ITfSource> pSource;
        if (SUCCEEDED(m_uiElementMgr.QueryInterface(&pSource)))
        {
            pSource->UnadviseSink(m_uiElementCookie);
            pSource.Release();
        }
        if (SUCCEEDED(m_context.QueryInterface(&pSource)))
        {
            pSource->UnadviseSink(m_textEditCookie);
            pSource.Release();
        }

        m_textStoreAcpServices.Release();
        m_context.Release();
        m_uiElementMgr.Release();
        m_threadMgr.Release();
    }
}

auto TextStore::Focus() -> HRESULT
{
    if (m_threadMgr == nullptr || m_hWnd == nullptr || m_documentMgr == nullptr)
    {
        logger::debug("Can't associate focus. Please first Initialize & set hwnd");
        return E_FAIL;
    }
    logger::debug("Associate Focus");
    m_pPrevDocMgr.Release();
    return m_threadMgr->AssociateFocus(m_hWnd, m_documentMgr, &m_pPrevDocMgr);
}

auto TextStore::TerminateComposition() const -> HRESULT
{
    if (m_context != nullptr)
    {
        if (CComQIPtr<ITfContextOwnerCompositionServices> pComposSvcs(m_context); pComposSvcs != nullptr)
        {
            return pComposSvcs->TerminateComposition(nullptr);
        }
    }
    return S_OK;
}

auto TextStore::ClearFocus() const -> HRESULT
{
    // Same handle guards as Focus(): teardown may reach this before TSF init
    // completed, and the calls below dereference all three.
    if (m_threadMgr == nullptr || m_hWnd == nullptr)
    {
        logger::debug("Can't clear focus. Please first Initialize & set hwnd");
        return E_FAIL;
    }
    logger::debug("Clear Focus");
    // Terminate any active composition before clearing focus.
    // Passing nullptr to AssociateFocus suspends the IME state machine instead of
    // cleanly ending it; the next Focus() call may then fail to recover, causing
    // the IME to silently swallow keystrokes without producing output.
    TerminateComposition();
    // Use an empty (but valid) DocumentMgr instead of nullptr.
    // This tells TSF "focus is here but there is no editable content",
    // allowing the IME to transition cleanly rather than hang.
    CComPtr<ITfDocumentMgr> emptyDocMgr;
    if (FAILED(m_threadMgr->CreateDocumentMgr(&emptyDocMgr)))
    {
        logger::warn("ClearFocus: failed to create empty DocumentMgr, falling back to nullptr");
    }
    CComPtr<ITfDocumentMgr> prevDocMgr;
    return m_threadMgr->AssociateFocus(m_hWnd, emptyDocMgr, &prevDocMgr);
}

auto TextStore::QueryInterface(REFIID riid, void **ppvObject) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    *ppvObject = nullptr;

    // IUnknown
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_ITextStoreACP))
    {
        *ppvObject = static_cast<ITextStoreACP *>(this);
    }
    else if (IsEqualIID(riid, IID_ITfContextOwnerCompositionSink))
    {
        *ppvObject = static_cast<ITfContextOwnerCompositionSink *>(this);
    }
    else if (IsEqualIID(riid, IID_ITfUIElementSink))
    {
        *ppvObject = static_cast<ITfUIElementSink *>(this);
    }
    else if (IsEqualIID(riid, IID_ITfTextEditSink))
    {
        *ppvObject = static_cast<ITfTextEditSink *>(this);
    }

    if (*ppvObject != nullptr)
    {
        AddRef();
        return S_OK;
    }

    return E_NOINTERFACE;
}

auto TextStore::AddRef() -> ULONG
{
    return ++m_refCount;
}

auto TextStore::Release() -> ULONG
{
    // Underflow guard: an extra Release must not wrap the counter — a wrapped
    // 0xFFFFFFFF would resurrect the object and leak it forever.
    if (m_refCount == 0)
    {
        logger::error("TextStore::Release called with a zero reference count.");
        return 0;
    }
    --m_refCount;
    if (m_refCount == 0)
    {
        delete this;
        return 0;
    }
    return m_refCount;
}

auto TextStore::AdviseSink(REFIID riid, IUnknown *pUnknown, DWORD dwMask) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    CComPtr<IUnknown> punkID;

    // Get the "real" IUnknown pointer. This needs to be done for comparison purposes.

    HRESULT hresult = pUnknown->QueryInterface(IID_PPV_ARGS(&punkID));
    if (FAILED(hresult))
    {
        return hresult;
    }

    hresult = E_INVALIDARG;
    if (punkID == m_adviseSinkCache.punkId)
    {
        m_adviseSinkCache.dwMask = dwMask;

        return S_OK;
    }
    if (nullptr != m_adviseSinkCache.punkId)
    {
        return CONNECT_E_ADVISELIMIT;
    }
    if (IsEqualIID(riid, IID_ITextStoreACPSink))
    {
        m_adviseSinkCache.dwMask = dwMask;
        m_adviseSinkCache.punkId = punkID;
        pUnknown->QueryInterface(IID_PPV_ARGS(&m_adviseSinkCache.pTextStoreAcpSink));
        pUnknown->QueryInterface(IID_PPV_ARGS(&m_textStoreAcpServices));
        hresult = S_OK;
    }

    return hresult;
}

auto TextStore::UnadviseSink(IUnknown *pUnknown) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    CComPtr<IUnknown>       punkID;
    CComPtr<IUnknown> const pUnknown1(pUnknown);

    /*
    Get the "real" IUnknown pointer. This needs to be done for comparison
    purposes.
    */
    HRESULT hresult = pUnknown1.QueryInterface(&punkID);
    if (FAILED(hresult))
    {
        return hresult;
    }

    if (punkID == m_adviseSinkCache.punkId)
    {
        m_adviseSinkCache.Clear();
        m_textStoreAcpServices.Release();
        hresult = S_OK;
    }
    else
    {
        hresult = CONNECT_E_NOCONNECTION;
    }
    return hresult;
}

auto TextStore::RequestLock(DWORD dwLockFlags, HRESULT *phrSession) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{} {:#X}", __func__, dwLockFlags);

    if (nullptr == m_adviseSinkCache.pTextStoreAcpSink)
    {
        return E_UNEXPECTED;
    }

    if (nullptr == phrSession)
    {
        return E_INVALIDARG;
    }

    *phrSession = E_FAIL;

    if (m_fLocked)
    {
        if ((dwLockFlags & TS_LF_SYNC) == TS_LF_SYNC)
        {
            logger::debug("RequestLock SYNC denied while locked (flags={:#x}) — the TIP edit session will fail", dwLockFlags);
            *phrSession = TS_E_SYNCHRONOUS;
            return S_OK;
        }

        logger::debug("RequestLock queued async (flags={:#x}), queue depth {}", dwLockFlags, m_lockQueue.size());
        m_lockQueue.push_back(dwLockFlags & TS_LF_READWRITE);
        *phrSession = TS_S_ASYNC;
        return S_OK;
    }

    LockDocument(dwLockFlags);
    logger::debug("RequestLock granted (flags={:#x})", dwLockFlags);
    {
        // Hold the shared_mutex for the duration of OnLockGranted to synchronize with the UI thread.
        //
        // Two threads access m_textEditor / m_candidateUi concurrently:
        //   - TSF thread  : writes data inside OnLockGranted (SetText, InsertText, etc.)
        //   - UI/render thread: reads data via RequestUpdate() (triggered by dirty flags)
        //
        // Lock level mirrors TSF semantics onto the C++ shared_mutex:
        //   - TS_LF_READWRITE → exclusive write_lock : UI thread must wait entirely.
        //   - TS_LF_READ      → shared  read_lock   : UI thread may read concurrently.
        //
        // IMPORTANT - scope must end BEFORE UnlockDocument():
        //   UnlockDocument() may immediately call RequestLock(READWRITE) again to service
        //   a pending lock upgrade. That call needs GetWriteLock(),
        //   which would deadlock if the shared_lock from the read branch is still held.
        //   The closing `}` below guarantees the C++ lock is released first.
        //
        // Reentrancy during OnLockGranted is handled above (m_fLocked guard):
        //   any nested RequestLock call returns early (TS_E_SYNCHRONOUS / TS_S_ASYNC / E_FAIL)
        //   and never reaches this point, so the mutex is never acquired twice on the same thread.
        if (IsLocked(TS_LF_READWRITE))
        {
            const auto lock = m_pTextService->GetWriteLock();
            *phrSession     = m_adviseSinkCache.pTextStoreAcpSink->OnLockGranted(dwLockFlags);
        }
        else
        {
            const auto lock = m_pTextService->GetReadLock();
            *phrSession     = m_adviseSinkCache.pTextStoreAcpSink->OnLockGranted(dwLockFlags);
        }
    } // ← shared_mutex released here, before UnlockDocument()
    UnlockDocument();

    // For any candidate update, TSF will call RequestLock with TS_LF_READWRITE.
    // And may call Update/End(choose a candidate with MSPY) or only Update.
    // 1. RequestLock (MSPY: choose a candidate via number key)
    //    ---- UpdateUIElement  → sets m_pendingChangeFlags | CandidateSelection
    //    ---- EndUIElement
    //    --other calls--
    //    ---- OnEndEdit        → calls MarkDirty (composition text changed)
    // 2. RequestLock (update candidate list: composition changed, direct key, etc.)
    //    ---- UpdateUIElement  → sets m_pendingChangeFlags | CandidateSelection
    //
    // Case 1 is handled by OnEndEdit. However, selection-only changes (TF_CLUIE_SELECTION)
    // do NOT trigger OnEndEdit because the composition text itself did not change.
    // This post-lock check is the only place that catches that case.
    if (const auto flags = std::exchange(m_pendingChangeFlags, DirtyFlag{}); flags != DirtyFlag{})
    {
        // The element-id gate applies to the selection bit only: a pending
        // selection is meaningless once EndUIElement reset the id. Everything
        // else must still publish — notably the candidate-list close queued
        // after the element ended, which the old blanket gate dropped; the
        // render thread then kept its last non-empty copy and the candidate
        // window outlived the composition.
        const auto publishable =
            m_currentUiElementId != TF_INVALID_UIELEMENTID ? flags : (flags & (DirtyFlag::CandidateList | DirtyFlag::Composition));
        if (publishable != DirtyFlag{})
        {
            m_pTextService->MarkDirty(publishable);
        }
    }
    return S_OK;
}

auto TextStore::GetStatus(TS_STATUS *pStatus) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (nullptr == pStatus)
    {
        return E_INVALIDARG;
    }

    pStatus->dwDynamicFlags = 0;
    pStatus->dwStaticFlags  = 0;

    return S_OK;
}

auto TextStore::QueryInsert(LONG acpStart, LONG acpEnd, ULONG /*textSize*/, LONG *pacpResultStart, LONG *pacpResultEnd) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (pacpResultStart == nullptr || pacpResultEnd == nullptr)
    {
        return E_INVALIDARG;
    }

    auto      &textEditor = m_pTextService->GetTextEditorWrite();
    const LONG bufferSize = static_cast<LONG>(textEditor.GetTextSize());
    if (acpStart > acpEnd || acpEnd > bufferSize)
    {
        return E_INVALIDARG;
    }

    size_t start = 0;
    size_t end   = 0;
    textEditor.GetClampedSelection(start, end);
    *pacpResultStart = std::min(std::max(acpStart, static_cast<LONG>(start)), bufferSize);
    *pacpResultEnd   = std::min(std::max(acpEnd, static_cast<LONG>(end)), bufferSize);
    return S_OK;
}

auto TextStore::GetSelection(ULONG startIndex, ULONG selectionSize, TS_SELECTION_ACP *pSelections, ULONG *pcFetched) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (nullptr == pSelections || nullptr == pcFetched)
    {
        return E_INVALIDARG;
    }
    if (!IsLocked(TS_LF_READ))
    {
        return TS_E_NOLOCK;
    }

    *pcFetched = 0;
    if (selectionSize > 0U && (startIndex == 0U || startIndex == TF_DEFAULT_SELECTION))
    {
        m_pTextService->GetTextEditorWrite().GetSelection(pSelections);
        tracer.log("AcpStart: {}, AcpEnd: {}", pSelections->acpStart, pSelections->acpEnd);
        *pcFetched = 1;
    }

    return S_OK;
}

auto TextStore::SetSelection(const ULONG selectionCount, const TS_SELECTION_ACP *pSelections) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (nullptr == pSelections || selectionCount > 1)
    {
        return E_INVALIDARG;
    }

    if (!IsLocked(TS_LF_READWRITE))
    {
        return TS_E_NOLOCK;
    }

    m_pTextService->GetTextEditorWrite().Select(pSelections);
    tracer.log("set acpStart {}, acpEnd {}", pSelections->acpStart, pSelections->acpEnd);
    // do not reverse TS_AE_START (not support choose selection dir)
    return S_OK;
}

auto TextStore::GetText(
    const LONG acpStart, LONG acpEnd, WCHAR *textBuffer, const ULONG textBufferSize, ULONG *textBufferCopied, TS_RUNINFO *runInfoBuffer,
    ULONG runInfoBufferSize, ULONG *runInfoBufferCopied, LONG *pacpNext
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}, {}, {}", __func__, acpStart, acpEnd);
    if (!IsLocked(TS_LF_READ))
    {
        return TS_E_NOLOCK;
    }

    if (textBufferCopied != nullptr)
    {
        *textBufferCopied = 0U;
    }

    if (runInfoBufferCopied != nullptr)
    {
        *runInfoBufferCopied = 0U;
    }

    if (pacpNext != nullptr)
    {
        *pacpNext = acpStart;
    }

    auto                   &textEditor = m_pTextService->GetTextEditorWrite();
    const std::wstring_view editorText = textEditor.GetText();
    const size_t            charSize   = editorText.size();
    if (acpEnd == -1)
    {
        acpEnd = static_cast<LONG>(charSize);
    }
    if (!((0 <= acpStart) && (acpStart <= acpEnd) && (acpEnd <= static_cast<LONG>(charSize))))
    {
        return TF_E_INVALIDPOS;
    }

    const auto uAcpStart = static_cast<size_t>(acpStart);
    const auto uAcpEnd   = static_cast<size_t>(acpEnd);

    if (uAcpStart == charSize)
    {
        return S_OK;
    }

    ULONG charCountToCopy = static_cast<ULONG>(uAcpEnd - uAcpStart);
    if (textBuffer != nullptr && textBufferSize > 0U)
    {
        const ULONG clampedCopy         = std::min(charCountToCopy, textBufferSize);
        const std::wstring_view svToCopy = editorText.substr(uAcpStart, clampedCopy);
        for (size_t i = 0; i < svToCopy.size(); i++)
        {
            textBuffer[i] = svToCopy[i];
        }
        charCountToCopy = clampedCopy;
    }
    else
    {
        // No usable buffer: nothing was copied. Reporting the full range as
        // "copied" (the old behavior) lied about the out-params; pacpNext below
        // would also have claimed characters past the buffer end as consumed.
        charCountToCopy = 0U;
    }

    if (textBufferCopied != nullptr)
    {
        *textBufferCopied = charCountToCopy;
    }

    if (runInfoBufferSize > 0U)
    {
        *runInfoBufferCopied  = 1U;
        runInfoBuffer->type   = TS_RT_PLAIN;
        runInfoBuffer->uCount = charCountToCopy;
    }

    if (pacpNext != nullptr)
    {
        *pacpNext = static_cast<int32_t>(uAcpStart + charCountToCopy);
    }

    return S_OK;
}

auto TextStore::SetText(DWORD /*dwFlags*/, LONG acpStart, LONG acpEnd, const WCHAR *pchText, ULONG cch, TS_TEXTCHANGE *pChange) -> HRESULT
{
    logger::debug("TextStore::SetText acp [{},{}] cch={}", acpStart, acpEnd, cch);
    auto tracer = FuncTracer("TextStore::{}", __func__);
    tracer.log("acpStart {}, acpEnd {}", acpStart, acpEnd);
    if (!IsLocked(TS_LF_READWRITE))
    {
        return TS_E_NOLOCK;
    }

    TS_SELECTION_ACP tsa;
    tsa.acpStart           = acpStart;
    tsa.acpEnd             = acpEnd;
    tsa.style.ase          = TS_AE_END; // not support control selection direction
    tsa.style.fInterimChar = FALSE;

    HRESULT hresult = SetSelection(1, &tsa);

    if (SUCCEEDED(hresult))
    {
        hresult = InsertTextAtSelection(0U, pchText, cch, &acpStart, &acpEnd, pChange);
    }

    return hresult;
}

auto TextStore::InsertTextAtSelection(
    DWORD dwFlags, const WCHAR *textBuffer, ULONG textBufferSize, LONG *pacpStart, LONG *pacpEnd, TS_TEXTCHANGE *pChange
) -> HRESULT
{
    logger::debug(
        "TextStore::InsertTextAtSelection count={} first={:#x}",
        textBufferSize,
        textBufferSize != 0U && textBuffer != nullptr ? textBuffer[0] : 0U);
    auto tracer = FuncTracer("TextStore::{} count {}", __func__, textBufferSize);
    LONG lTemp  = 0;
    if (nullptr == pacpStart)
    {
        pacpStart = &lTemp;
    }

    if (nullptr == pacpEnd)
    {
        pacpEnd = &lTemp;
    }

    if (!IsLocked(TS_LF_READWRITE))
    {
        return TS_E_NOLOCK;
    }

    LONG acpStart  = 0;
    LONG acpOldEnd = 0;
    m_pTextService->GetTextEditorWrite().GetSelection(&acpStart, &acpOldEnd);
    tracer.log("Current Selection: {}, {}", acpStart, acpOldEnd);

    if ((dwFlags & TS_IAS_QUERYONLY) == TS_IAS_QUERYONLY)
    {
        *pacpStart = acpStart;
        *pacpEnd   = acpOldEnd;
        return S_OK;
    }

    // may nullptr + 0, legal.
    if (!m_pTextService->GetTextEditorWrite().InsertText(textBuffer, textBufferSize))
    {
        return E_FAIL;
    }

    // 取最大值而不是当前值：提交那一刻 TIP 会用最终文字替换组字串，届时长度已经不是
    // 原始拼音的长度；而漏进宿主字面的恰恰是那些原始按键。
    m_composingLength = std::max(m_composingLength, m_pTextService->GetTextEditorWrite().GetText().size());
    // 组字内容的每次变化都算"仍在组字"，覆盖 OnStartComposition 之前就开始的会话。
    Ime::Skyrim::MarkCompositionActive();

    auto acpNewEnd = acpStart + static_cast<LONG>(textBufferSize);
    tracer.log("Insert Success: new end {}", acpNewEnd);

    if ((dwFlags & TS_IAS_NOQUERY) != TS_IAS_NOQUERY)
    {
        *pacpStart = acpStart;
        *pacpEnd   = acpNewEnd;
    }

    pChange->acpStart  = acpStart;
    pChange->acpOldEnd = acpOldEnd;
    pChange->acpNewEnd = acpNewEnd;
    m_fLayoutChanged   = true;

    // Direct (composition-less) insert: some TIPs deliver typed characters by
    // writing straight into the document instead of letting them pass through
    // as WM_CHAR — Google 日本語入力's 半角英数 mode is the reported one. The
    // composition-end callback is the only exit toward the game, so without
    // this the text stayed in the buffer and the user could not type at all in
    // that mode while the same IME's Japanese composition worked fine.
    if (!m_fCompositionActive)
    {
        DeliverDirectInsert(textBuffer, textBufferSize);
    }
    return S_OK;
}

void TextStore::DeliverDirectInsert(const WCHAR *text, ULONG count)
{
    // Runs inside the TIP's edit session (RequestLock holds the service write
    // lock), i.e. the same context OnEndComposition commits from when it fires
    // within a lock grant — SendUiString only queues/posts game messages, so
    // calling it here is safe by the same precedent.
    if (text == nullptr || count == 0)
    {
        return;
    }
    const std::wstring inserted(text, count);
    // Same focus guard as the composition commit: when an OS-level window
    // switch is mid-flight, pushing text into the game is wrong (no field is
    // there to receive it) — drop the characters but still clear the buffer.
    const bool windowFocused = GetFocus() == m_hWnd;
    if (m_OnEndCompositionCallback == nullptr || !windowFocused)
    {
        logger::debug(
            "Direct insert of {} unit(s) dropped (callback={}, window focused {})",
            inserted.size(),
            m_OnEndCompositionCallback != nullptr,
            windowFocused
        );
    }
    else
    {
        // Text was confirmed in this mode: remember it for the next session
        // (see ITextService::StampRememberedConversionModeFromLive). This is the
        // 半角英数 case the report is about — the mode must survive the console
        // being closed and reopened. Stamped before the skip below: a delivered
        // engine echo confirms the mode just as well as our own delivery would.
        m_pTextService->StampRememberedConversionModeFromLive();
        // Same passthrough skip rule as the WM_CHAR forwarding path (see
        // CharDelivery::ShouldForwardPassthroughChar): an EngineEvents-channel
        // external ImGui host already receives the engine's own DirectInput echo
        // of the physical key. "The keys never produced engine characters" only
        // holds for the Win32 message chain the IME sits on — the engine reads
        // the keyboard below it — so delivering here too would type every
        // character twice (the WM_CHAR half of this doubling was 2026-10-24's
        // Tailor rename-field report).
        {
            // Same reasoning as the WM_CHAR forwarding path: the engine echo this
            // skip guarded against is neutralized at the dispatch hook
            // (CharEchoRegistry), so this delivery is the host's only copy.
            //
            // First delivery of the run at info (this path is the diagnosis for the
            // "nothing appears" report), the rest at debug: direct input arrives one
            // character at a time and would otherwise flood a default-level log.
            // Atomic because a TSF backend can exist per thread.
            static std::atomic<bool> firstDeliveryLogged{false};
            if (!firstDeliveryLogged.exchange(true))
            {
                logger::info("Direct (composition-less) insert of {} unit(s): delivering to the game", inserted.size());
            }
            else
            {
                logger::debug("Direct (composition-less) insert of {} unit(s): delivering to the game", inserted.size());
            }
            // Same Caps Lock rule as the WM_CHAR forwarding path (see
            // Skyrim::NormalizeCapsCaseIfBlockerLoaded): the IME decided this
            // letter's case against the OS Caps Lock state, while a caps-blocking
            // mod removes that toggle from the game's own character generation —
            // and an IME that types through the document never goes through the
            // WM_CHAR branch, so both paths need it. The composition-commit path
            // above stays untouched: that text is the IME's explicit output.
            std::wstring delivered(inserted);
            for (auto &ch : delivered)
            {
                ch = Ime::Skyrim::NormalizeCapsCaseIfBlockerLoaded(ch);
            }
            // No erase compensation needed: the keys never produced engine
            // characters (the IME consumed them above the engine's poll), and the
            // dispatch hook now neutralizes the echoes it used to leave behind —
            // see CharEchoRegistry.
            Ime::Skyrim::SendUiString(delivered);
        }
    }
    auto &textEditor = m_pTextService->GetTextEditorWrite();
    textEditor.Select(0, 0);
    textEditor.ClearText();
    m_pTextService->MarkDirty(DirtyFlag::Composition);
}

auto TextStore::GetFormattedText(LONG /*acpStart*/, LONG /*acpEnd*/, IDataObject **ppDataObject) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    if (nullptr == ppDataObject)
    {
        return E_INVALIDARG;
    }

    *ppDataObject = nullptr;

    if (!IsLocked(TS_LF_READ))
    {
        return TS_E_NOLOCK;
    }
    return E_NOTIMPL;
}

auto TextStore::GetEmbedded(LONG /*acpPos*/, REFGUID /*rguidService*/, REFIID /*riid*/, IUnknown ** /*ppunk*/) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    // this implementation doesn't support embedded objects
    return E_NOTIMPL;
}

auto TextStore::QueryInsertEmbedded(const GUID * /*pguidService*/, const FORMATETC * /*pFormatEtc*/, BOOL *pfInsertable) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    // this implementation doesn't support embedded objects
    *pfInsertable = FALSE;

    return S_OK;
}

auto TextStore::InsertEmbedded(
    DWORD /*dwFlags*/, LONG /*acpStart*/, LONG /*acpEnd*/, IDataObject * /*pDataObject*/, TS_TEXTCHANGE * /*pChange*/
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    // this implementation doesn't support embedded objects
    return E_NOTIMPL;
}

auto TextStore::RequestSupportedAttrs(DWORD /*dwFlags*/, ULONG filterAttrCount, const TS_ATTRID * /*filterAttrs*/) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{} filterAttrCount {}", __func__, filterAttrCount);

    return E_NOTIMPL;
}

auto TextStore::RequestAttrsAtPosition(
    LONG /*acpPos*/, ULONG /*filterAttrCount*/, const TS_ATTRID * /*filterAttrs*/, DWORD /*dwFlags*/
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    return E_NOTIMPL;
}

auto TextStore::RequestAttrsTransitioningAtPosition(
    LONG /*acpPos*/, ULONG /*filterAttrCount*/, const TS_ATTRID * /*filterAttrs*/, DWORD /*dwFlags*/
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    return E_NOTIMPL;
}

auto TextStore::FindNextAttrTransition(
    LONG /*acpStart*/, LONG /*acpStop*/, ULONG /*filterAttrCount*/, const TS_ATTRID * /*filterAttrs*/, DWORD /*dwFlags*/, LONG * /*pacpNext*/,
    BOOL * /*pfFoundTransition*/, LONG * /*foundOffset*/
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    return E_NOTIMPL;
}

auto TextStore::RetrieveRequestedAttrs(ULONG attrCount, TS_ATTRVAL * /*attrVals*/, ULONG * /*pcFetched*/) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{} attrCount {}", __func__, attrCount);

    return E_NOTIMPL;
}

auto TextStore::GetEndACP(LONG *pacpEnd) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (!IsLocked(TS_LF_READ))
    {
        return TS_E_NOLOCK;
    }

    if (nullptr == pacpEnd)
    {
        return E_INVALIDARG;
    }

    *pacpEnd = static_cast<LONG>(m_pTextService->GetTextEditorWrite().GetTextSize());
    return S_OK;
}

auto TextStore::GetActiveView(TsViewCookie *pViewCookie) -> HRESULT
{
    auto tracer  = FuncTracer("TextStore::{}", __func__);
    *pViewCookie = EDIT_VIEW_COOKIE;
    return S_OK;
}

auto TextStore::GetACPFromPoint(TsViewCookie /*vcView*/, const POINT * /*ptScreenPos*/, DWORD /*dwFlags*/, LONG * /*pacpPos*/) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    return E_NOTIMPL;
}

auto TextStore::GetTextExt(TsViewCookie vcView, LONG acpStart, LONG acpEnd, RECT *pRect, BOOL *pfIsClipped) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    if (nullptr == pRect || nullptr == pfIsClipped)
    {
        return E_INVALIDARG;
    }

    *pfIsClipped = FALSE;
    ZeroMemory(pRect, sizeof(RECT));

    if (EDIT_VIEW_COOKIE != vcView)
    {
        return E_INVALIDARG;
    }

    if (!IsLocked(TS_LF_READ))
    {
        return TS_E_NOLOCK;
    }

    if (acpStart == acpEnd)
    {
        // Spec says "TS_E_INVALIDARG — start and end positions are equal", but
        // the Windows SDK defines no such constant (TextStor.h's TS_E_ family
        // has no INVALIDARG); E_INVALIDARG is what the platform offers.
        return E_INVALIDARG;
    }

    // Spec: positions outside the document must fail with TS_E_INVALIDPOS so a
    // TIP with a stale ACP cache resyncs instead of laying out garbage.
    if (acpStart < 0 || acpEnd < 0 || acpStart > acpEnd ||
        acpEnd > static_cast<LONG>(m_pTextService->GetTextEditorWrite().GetTextSize()))
    {
        return TS_E_INVALIDPOS;
    }

    GetClientRect(m_hWnd, pRect);
    MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(pRect), 2);
    return S_OK;
}

auto TextStore::GetScreenExt(TsViewCookie vcView, RECT *pRect) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{} cookie {}", __func__, vcView);

    if (nullptr == pRect || EDIT_VIEW_COOKIE != vcView)
    {
        return E_INVALIDARG;
    }

    ZeroMemory(pRect, sizeof(RECT));
    if (m_hWnd == nullptr)
    {
        // No view window yet (called before SetHWND): report failure instead of
        // returning S_OK with an all-zero client rect.
        return E_FAIL;
    }
    GetClientRect(m_hWnd, pRect);
    MapWindowPoints(m_hWnd, nullptr, reinterpret_cast<LPPOINT>(pRect), 2);
    return S_OK;
}

auto TextStore::GetWnd(TsViewCookie vcView, HWND *pHwnd) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (EDIT_VIEW_COOKIE == vcView)
    {
        *pHwnd = m_hWnd;
        return S_OK;
    }
    return E_INVALIDARG;
}

auto TextStore::InsertEmbeddedAtSelection(
    DWORD /*dwFlags*/, IDataObject * /*pDataObject*/, LONG * /*pacpStart*/, LONG * /*pacpEnd*/, TS_TEXTCHANGE * /*pChange*/
) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);

    return E_NOTIMPL;
}

auto TextStore::OnStartComposition(ITfCompositionView *pComposition, BOOL *pfOk) -> HRESULT
{
    logger::debug("TSF composition started (window focused {})", GetFocus() == m_hWnd);
    *pfOk = TRUE;
    // No AddRef here: the view is owned by TSF for the lifetime of the
    // composition, and this sink never stores the pointer — the old AddRef
    // leaked one reference (and transitively its context/document refs) on
    // every composition session.
    m_fCompositionActive = true;
    State::GetInstance().Set(State::IN_COMPOSING);
    m_composingLength = 0;
    // 立刻通知宿主界面"开始组字"：等游戏线程下一帧再发布，第一个字母已经作为
    // CharEvent 被它收进字面了。
    Ime::Skyrim::MarkCompositionActive();
    // Behavioral mode inference: a Chinese TIP only starts composing in native
    // (Chinese) mode — raw letters never begin a composition there, and IMEs
    // that publish no mode compartment (WeChat IME) are still tracked this way;
    // the compartment watchers provide the instant updates where they actually
    // fire.
    //
    // Japanese must NOT be asserted here: Microsoft IME composes 全角英数/半角英数
    // as well, so "a composition is running" proves nothing there and only its
    // content does — corrected on every update and again at the commit (see
    // ApplyCompositionScriptEvidence).
    if (PRIMARYLANGID(m_pTextService->GetInputLanguageId()) != LANG_JAPANESE)
    {
        // A composition proves "native mode" for a Chinese TIP — except in
        // 全角英数, where the IME composes too (the same shape that used to flip
        // Japanese Ａ into あ). Adding NATIVE there turned 0x8 into 0x9 at the
        // first keystroke, the commit stamped 0x9 as the remembered mode, and
        // the next console open came back in 中 全角 (in-game report,
        // 2026-10-17). A real 中/英 switch is published by the IME itself.
        const auto &mode = State::GetInstance().GetConversionMode();
        if (!(mode.IsFullShape() && !mode.IsNative()))
        {
            State::GetInstance().AddConversionModeFlag(State::ConversionMode::Flags::NATIVE);
        }
    }
    return S_OK;
}

auto TextStore::OnUpdateComposition(ITfCompositionView * /*pComposition*/, ITfRange * /*pRangeNew*/) -> HRESULT
{
    logger::debug("TSF composition updated");
    State::GetInstance().Set(State::IN_COMPOSING);
    // Japanese: the preedit content is the only mode evidence there is (see
    // ApplyCompositionScriptEvidence). Reading the editor text takes the same
    // lock discipline as the commit below, because the render thread copies the
    // same state under it.
    auto lock = m_pTextService->GetSinkWriteLock(m_fLocked != FALSE);
    ApplyCompositionScriptEvidence(*m_pTextService, m_pTextService->GetTextEditorWrite().GetText());
    return S_OK;
}

auto TextStore::OnEndComposition(ITfCompositionView * /*pComposition*/) -> HRESULT
{
    auto  tracer     = FuncTracer("TextStore::{}", __func__);
    // Cleared before the commit callback runs: from here on the composition is
    // over, so a document write the TIP still performs is no longer a preedit
    // update and must not be gated out — InsertTextAtSelection delivers it
    // through the direct-insert path instead of swallowing it. The standard flow
    // writes the final text BEFORE ending the composition, so this only matters
    // for the reverse order.
    m_fCompositionActive = false;
    // Composition over: clear the flags HERE, not at the end of the function.
    // The commit callback below (SendUiString), the mode stamp and the
    // candidate-UI close can each fail or re-enter, and a flag left standing
    // makes HandleCharMessage drop every WM_CHAR as a composition echo —
    // Google 日本語入力's half-width alphanumeric mode types straight through
    // WM_CHAR with no composition at all, so the whole mode went silent until
    // the IME was switched (in-game report, 2026-10-17: "test" and "a" were
    // dropped one keystroke at a time after a Japanese commit).
    State::GetInstance().ClearComposing();
    // Composition sinks fire OUTSIDE the TSF document lock (unlike the
    // ITextStoreACP methods inside OnLockGranted), so the editor/candidate
    // mutations below must take the service lock themselves — the render
    // thread copies the same state under that lock in RequestUpdate. When the
    // sink fires INSIDE a lock grant (a TIP ending its composition within its
    // edit session), RequestLock already holds the mutex and m_fLocked is set:
    // taking it again would deadlock. Safe against re-entrancy otherwise:
    // every TerminateComposition caller (TextService::AbortIme, ClearFocus)
    // releases the lock before calling it, and the callback here (SendUiString)
    // only posts a game message.
    auto  lock       = m_pTextService->GetSinkWriteLock(m_fLocked != FALSE);
    auto &textEditor = m_pTextService->GetTextEditorWrite();
    // Inject the committed text only while our window still owns the thread's
    // keyboard focus. When an OS-level window switch (Win+Shift+S, alt-tab,
    // clicking away) terminates the composition, the focus is already gone:
    // pushing the partial string into the game from inside the focus transition
    // is both wrong (no field is there to receive it) and the suspected crash
    // window of the old WM_KILLFOCUS FIXME. A normal commit (space / enter /
    // candidate pick) still has focus and passes unchanged.
    if (m_OnEndCompositionCallback != nullptr && GetFocus() == m_hWnd)
    {
        const std::wstring committed = textEditor.GetText();
        logger::debug(
            "TSF composition ended, committing {} characters: '{}'",
            committed.size(),
            committed.size() <= 16 ? WCharUtils::ToString(committed) : WCharUtils::ToString(committed.substr(0, 16)));
        // The committed text is the last word on the mode it was typed in:
        // correct State BEFORE the stamp, or the stamp persists the stale value
        // and a 全角英数 commit keeps 「あ」 alive into the next session.
        ApplyCompositionScriptEvidence(*m_pTextService, committed);
        // Text was confirmed in this mode: remember it for the next session
        // (see ITextService::StampRememberedConversionModeFromLive).
        m_pTextService->StampRememberedConversionModeFromLive();
        m_OnEndCompositionCallback(committed);
    }
    else
    {
        logger::debug(
            "TSF composition ended WITHOUT commit (callback={}, window focused {})",
            m_OnEndCompositionCallback != nullptr,
            GetFocus() == m_hWnd);
    }
    textEditor.Select(0, 0);
    textEditor.ClearText();
    {
        if (auto &candidateUi = m_pTextService->GetCandidateUiWrite(); !candidateUi.empty())
        {
            candidateUi.Close();
        }
    }
    // Publish directly instead of queueing pending flags: EndUIElement has
    // usually reset the element id before this runs (the pending path is
    // gated on it), and without a publish the render thread keeps its last
    // non-empty copy — the candidate window outlived the composition.
    // MarkDirty is an atomic flag, safe inside the document lock this sink
    // fires under.
    m_pTextService->MarkDirty(DirtyFlag::Composition | DirtyFlag::CandidateList);
    return S_OK;
}

auto TextStore::BeginUIElement(DWORD dwUIElementId, BOOL *pbShow) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (dwUIElementId == TF_INVALID_UIELEMENTID || pbShow == nullptr)
    {
        return E_INVALIDARG;
    }

    *pbShow              = TRUE;
    m_currentCandidateUi = nullptr;
    m_currentUiElementId = TF_INVALID_UIELEMENTID;
    if (SUCCEEDED(GetCandidateInterface(dwUIElementId, &m_currentCandidateUi)))
    {
        // Only claim the candidate state once the interface is actually ours.
        // Google 日本語入力 calls BeginUIElement on its way out of a composition
        // and the interface lookup fails there; setting the bit before the
        // lookup left IN_CAND_CHOOSING standing for the rest of the session,
        // which the WM_CHAR gate then read as "composition echo" and dropped
        // every 半角英数 keystroke (in-game report, 2026-10-17).
        State::GetInstance().Set(State::IN_CAND_CHOOSING);
        m_currentUiElementId = dwUIElementId;
        // Pull the initial list NOW. The TIP is free to register the element
        // with its content already in place and fire no content-bearing
        // UpdateUIElement afterwards — BeginUIElement was the only hook that
        // touched the interface, so such a first page never rendered: the
        // candidate window showed the bare composition with an empty list
        // until the next keystroke's edit session flushed the pending flags.
        // DoUpdateUIElement re-reads through m_currentCandidateUi and
        // publishes under the same in-lock/out-of-lock rules as the update
        // sink; a S_FALSE dismissal above just means the list was not ready
        // yet and the TIP will re-create the element.
        const HRESULT fill = DoUpdateUIElement();
        logger::debug("Candidate UI element {} registered, initial fill {:#x}", dwUIElementId, static_cast<unsigned>(fill));
    }
    return S_OK;
}

auto TextStore::UpdateUIElement(const DWORD dwUIElementId) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (dwUIElementId == TF_INVALID_UIELEMENTID)
    {
        return E_INVALIDARG;
    }
    if (m_currentUiElementId != dwUIElementId)
    {
        return S_OK;
    }

    HRESULT hresult = S_OK;
    m_currentCandidateUi.Release();
    if (FAILED(GetCandidateInterface(dwUIElementId, &m_currentCandidateUi)))
    {
        m_currentCandidateUi.Release();
    }
    else
    {
        hresult = DoUpdateUIElement();
    }
    return hresult;
}

auto TextStore::EndUIElement(DWORD dwUIElementId) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    if (dwUIElementId == TF_INVALID_UIELEMENTID)
    {
        return E_INVALIDARG;
    }
    if (m_currentUiElementId != dwUIElementId)
    {
        return S_OK;
    }
    m_currentUiElementId = TF_INVALID_UIELEMENTID;
    m_currentCandidateUi.Release();
    // IMPORTANT: Do NOT close CandidateUI here - keep cache until composition ends.
    //
    // Our CandidateUI is a cache, NOT tied to system UIElement lifecycle.
    // UIElement events (e.g., EndUIElement) are just notifications.
    //
    // Example: MSPY closes/reopens UIElement after each candidate selection.
    // If we close our cache on EndUIElement, we'd lose data prematurely.
    //
    // The cache can even persist beyond composition end (e.g., for reconversion/debugging).
    //
    // m_pTextService->GetCandiDateUiWrite().Close();  // Intentionally disabled
    State::GetInstance().Clear(State::IN_CAND_CHOOSING);
    return S_OK;
}

auto TextStore::CommitCandidate(UINT index) const -> bool
{
    if (m_currentCandidateUi == nullptr)
    {
        return false;
    }
    // The UI list is page-relative; SetSelection takes a GLOBAL candidate index
    // (see the comment in DoUpdateUIElement). Without the page offset a click on
    // page 2 selected the wrong entry.
    const DWORD globalIndex = m_pTextService->GetCandidateUiWrite().FirstIndex() + index;
    if (SUCCEEDED(m_currentCandidateUi->SetSelection(globalIndex)))
    {
        return SUCCEEDED(m_currentCandidateUi->Finalize());
    }
    return false;
}

auto TextStore::ChangeCandidatePage(const int delta) const -> bool
{
    if (m_currentCandidateUi == nullptr || delta == 0)
    {
        return false;
    }
    const UINT   vk     = delta > 0 ? VK_NEXT : VK_PRIOR;
    const LPARAM lParam = 0;

    // Preferred: the TIP's own integration hook for host-drawn candidate UIs
    // (Win8+). This is exactly the question "does the TIP want this key", and
    // it does not involve the TSF message pump (see ImeWnd::Run's comment on
    // why the pump is banned here).
    CComPtr<ITfIntegratableCandidateListUIElement> integratable;
    if (SUCCEEDED(m_currentCandidateUi->QueryInterface(IID_PPV_ARGS(&integratable))) && integratable != nullptr)
    {
        BOOL eaten = FALSE;
        if (SUCCEEDED(integratable->OnKeyDown(vk, lParam, &eaten)) && eaten != FALSE)
        {
            logger::debug("Candidate page change forwarded to the TIP via ITfIntegratableCandidateListUIElement (vk={:#x})", vk);
            return true;
        }
    }

    // Fallback: route the key through ITfKeystrokeMgr, the documented way for a
    // client to hand a keystroke to the active text service.
    auto keystrokeMgr = TsfSupport::GetSingleton().GetKeystrokeMgr();
    if (keystrokeMgr != nullptr)
    {
        BOOL eaten = FALSE;
        if (SUCCEEDED(keystrokeMgr->TestKeyDown(vk, lParam, &eaten)) && eaten != FALSE)
        {
            if (SUCCEEDED(keystrokeMgr->KeyDown(vk, lParam, &eaten)) && eaten != FALSE)
            {
                logger::debug("Candidate page change forwarded to the TIP via ITfKeystrokeMgr (vk={:#x})", vk);
                return true;
            }
        }
    }

    logger::debug("Candidate page change (vk={:#x}) was not consumed by the TIP", vk);
    return false;
}

auto TextStore::GetCandidateInterface(const DWORD dwUIElementId, ITfCandidateListUIElementBehavior **pInterface) const -> HRESULT
{
    CComPtr<ITfUIElement> tfUiElement;
    const HRESULT         hresult = m_uiElementMgr->GetUIElement(dwUIElementId, &tfUiElement);
    // Return the HRESULT, never throw: both call sites are TSF COM callbacks
    // (BeginUIElement / UpdateUIElement) whose SUCCEEDED/FAILED branches handle
    // stale element ids, and a CAtlException thrown here would unwind straight
    // through TSF's non-C++ frames into the message loop — no handler below it,
    // so the process would terminate.
    if (FAILED(hresult))
    {
        return hresult;
    }
    return tfUiElement.QueryInterface(pInterface);
}

auto TextStore::GetCandInfo(ITfCandidateListUIElementBehavior *pCandidateList, CandidateInfo &candidateInfo) -> HRESULT
{
    if (pCandidateList == nullptr)
    {
        return E_INVALIDARG;
    }

    UINT    pageCount = 0;
    HRESULT hresult   = pCandidateList->GetPageIndex(nullptr, 0, &pageCount);
    if (FAILED(hresult))
    {
        return hresult;
    }
    if (SUCCEEDED(hresult) && pageCount == 0)
    {
        return S_FALSE;
    }

    std::vector<UINT> candidateIdxPerPage(pageCount);
    hresult = pCandidateList->GetPageIndex(candidateIdxPerPage.data(), pageCount, &pageCount);
    ATLENSURE_RETURN(SUCCEEDED(hresult));

    UINT currentPage = 0;
    UINT count       = 0;
    hresult          = pCandidateList->GetCount(&count);
    ATLENSURE_RETURN(SUCCEEDED(hresult) && count > 0U);
    hresult = pCandidateList->GetCurrentPage(&currentPage);

    if (SUCCEEDED(hresult))
    {
        // currentPage is reported by the TIP and is not guaranteed to be within
        // the page table we just read: indexing with it would be out of bounds,
        // and pageCount - 1 underflows for a single-page list. Treat an
        // inconsistent answer as a failure so the caller dismisses the element.
        if (currentPage >= pageCount)
        {
            return E_FAIL;
        }
        candidateInfo.pageStart   = candidateIdxPerPage[currentPage];
        candidateInfo.pageEnd     = currentPage < pageCount - 1 ? candidateIdxPerPage[currentPage + 1] : count;
        candidateInfo.pageCount   = pageCount;
        candidateInfo.currentPage = currentPage;
        candidateInfo.totalCount  = count;
        return S_OK;
    }

    return E_FAIL;
}

auto TextStore::DoUpdateUIElement() -> HRESULT
{
    DWORD updateFlags = 0;
    if (FAILED(m_currentCandidateUi->GetUpdatedFlags(&updateFlags)))
    {
        return E_FAIL;
    }

    CandidateInfo info{};
    if (const HRESULT candInfo = GetCandInfo(m_currentCandidateUi, info); candInfo == S_FALSE)
    {
        // Zero pages: nothing to render, and ACCEPTING the element pins an
        // empty list — later selection-only updates early-return below and
        // would never fill it. Dismiss instead so the TIP re-creates (and
        // re-Begins) the element once the real page table is ready. No service
        // lock is held here yet, so the synchronous sink re-entry that Abort()
        // may trigger is safe.
        logger::info("Candidate UI element {} has no pages; dismissed, waiting for the TIP to re-create it", m_currentUiElementId);
        m_currentCandidateUi->Abort();
        return S_FALSE;
    }
    else if (SUCCEEDED(candInfo))
    {
        UINT selection = 0;
        if (FAILED(m_currentCandidateUi->GetSelection(&selection)))
        {
            return E_FAIL;
        }

        // UIElement sinks fire OUTSIDE the TSF document lock (unlike the
        // ITextStoreACP methods inside OnLockGranted), so the candidate state
        // mutations below must take the service lock themselves — the render
        // thread copies m_candidateUi under the very same lock in
        // RequestUpdate. When the sink fires inside a lock grant (a TIP
        // refreshing its candidate UI within its edit session), RequestLock
        // already holds the mutex and m_fLocked is set: taking it again would
        // deadlock. The COM calls above stay outside either way: they touch
        // only IME-thread state.
        //
        // NOTE: the candidateUi mutations are inside the lock, but every
        // m_currentCandidateUi COM call (the GetString sweep above, and BOTH
        // Abort() calls) must stay OUTSIDE it: Abort() makes the TIP dismiss
        // the element, which can synchronously re-enter UpdateUIElement →
        // GetSinkWriteLock on this same non-recursive mutex. Hence the
        // abortAfter deferral below.
        bool    abortCurrentUi = false;
        HRESULT hresult        = S_OK;
        // Page-relative selection, clamped on BOTH ends: below the page start
        // the unsigned subtraction would underflow into a huge value no
        // candidate matches; at/after the page end points outside the current
        // page (a short final page can be smaller than the page size).
        const DWORD pageSize          = info.pageEnd > info.pageStart ? info.pageEnd - info.pageStart : 0;
        DWORD       relativeSelection = selection > info.pageStart ? selection - info.pageStart : 0;
        if (pageSize > 0 && relativeSelection >= pageSize)
        {
            relativeSelection = pageSize - 1;
        }
        // Read the page's strings BEFORE taking the sink lock — per the NOTE
        // above, every m_currentCandidateUi COM call must stay outside it.
        std::vector<std::string> pageCandidates;
        pageCandidates.reserve(pageSize);
        for (UINT index = info.pageStart, j = 0; index < info.pageEnd; ++j, ++index)
        {
            CComBSTR candidateStr;
            if (FAILED(m_currentCandidateUi->GetString(index, &candidateStr)) || candidateStr == nullptr)
            {
                // Abort AFTER releasing the lock — see the NOTE above.
                abortCurrentUi = true;
                hresult        = E_FAIL;
                break;
            }

            auto fmt = std::format(L"{}. ", j + 1);
            fmt.append(candidateStr);
            pageCandidates.push_back(WCharUtils::ToString(fmt));
        }
        {
            auto lock         = m_pTextService->GetSinkWriteLock(m_fLocked != FALSE);
            auto &candidateUi = m_pTextService->GetCandidateUiWrite();
            candidateUi.SetSelection(relativeSelection);
            // The empty() guard: a selection-only update must not keep a never-filled
            // list empty — fall through to the full refill instead.
            if (updateFlags == TF_CLUIE_SELECTION && candidateUi.FirstIndex() == info.pageStart && !candidateUi.empty())
            {
                if (m_fLocked)
                {
                    // Inside a document lock a nested lock request is forbidden by
                    // TSF: defer to the post-lock consumer (RequestLock tail /
                    // OnEndEdit), which MarkDirty()s the pending flag.
                    m_pendingChangeFlags |= DirtyFlag::CandidateSelection;
                }
                else
                {
                    // Outside any document lock nothing is scheduled to consume the
                    // pending flag — the next lock could be a long time coming — so
                    // publish the selection change now.
                    m_pTextService->MarkDirty(DirtyFlag::CandidateSelection);
                }
                return S_OK; // No need to update candidate list if only selection changed.
            }

            // if only selection change but page changed, we still need to update candidate list.
            if (m_fLocked)
            {
                // Inside a document lock the pending flag is consumed by the
                // post-lock tail of RequestLock (or the next OnEndEdit).
                m_pendingChangeFlags |= DirtyFlag::CandidateList;
            }
            else
            {
                // Outside any document lock nothing is scheduled to consume the
                // pending flag: a single keystroke followed by an idle user (no
                // further edit session) would leave the refreshed list invisible
                // to the render thread indefinitely — the "composition shows, no
                // candidates" bug with single-character input. Publish now, while
                // still holding the mutex: the render thread's RequestUpdate
                // blocks on it and copies the fully refilled list below.
                m_pTextService->MarkDirty(DirtyFlag::CandidateList);
            }
            candidateUi.Close();
            candidateUi.SetFirstIndex(info.pageStart);
            // Page geometry for the "‹ 1/5 ›" control. pageEnd - pageStart is
            // the TIP's own page size (the last page may be shorter).
            candidateUi.SetPageInfo(info.pageEnd - info.pageStart, info.currentPage, info.pageCount, info.totalCount);
            candidateUi.Reserve(info.pageEnd - info.pageStart);
            for (std::string &candidate : pageCandidates)
            {
                candidateUi.PushBack(std::move(candidate));
            }
            // Close() above reset the selection and a refill must not leave it
            // at 0: a full refresh (page turn, new composition page) would snap
            // the highlight back to the first entry while the TIP's real
            // selection moved on, committing the wrong candidate on Enter. The
            // Imm32 path fills then selects for the same reason.
            candidateUi.SetSelection(relativeSelection);
        }
        if (abortCurrentUi)
        {
            m_currentCandidateUi->Abort();
        }
        return hresult;
    }
    // GetCandInfo failed: dismiss the element. Lock is NOT held here (the
    // scoped block above released it), so the synchronous sink re-entry that
    // Abort() may trigger is safe.
    m_currentCandidateUi->Abort();
    return E_FAIL;
}

auto TextStore::OnEndEdit(ITfContext * /*pic*/, TfEditCookie /*ecReadOnly*/, ITfEditRecord * /*pEditRecord*/) -> HRESULT
{
    auto tracer = FuncTracer("TextStore::{}", __func__);
    m_pTextService->MarkDirty(m_pendingChangeFlags | DirtyFlag::Composition);
    return S_OK;
}

void TextStore::LockDocument(const DWORD dwLockFlags)
{
    m_fLocked    = TRUE;
    m_dwLockType = dwLockFlags;
}

void TextStore::UnlockDocument()
{
    HRESULT hresult = S_OK;

    m_fLocked    = FALSE;
    m_dwLockType = 0;

    // if there is a pending lock upgrade, grant it
    while (!m_lockQueue.empty())
    {
        const DWORD currentLockType = m_lockQueue.front();
        m_lockQueue.pop_front();
        RequestLock(currentLockType, &hresult);
    }

    // if any layout changes occurred during the lock, notify the manager
    if (m_fLayoutChanged)
    {
        m_fLayoutChanged = false;
        // The sink can be gone by now: a nested UnadviseSink during OnLockGranted
        // clears it, and RequestLock guards the same pointer for that reason.
        if (m_adviseSinkCache.pTextStoreAcpSink != nullptr)
        {
            m_adviseSinkCache.pTextStoreAcpSink->OnLayoutChange(TS_LC_CHANGE, EDIT_VIEW_COOKIE);
        }
    }
}

auto TextStore::IsLocked(const DWORD dwLockType) const -> bool
{
    return m_fLocked && (m_dwLockType & dwLockType) != 0U;
}
} // namespace Tsf
