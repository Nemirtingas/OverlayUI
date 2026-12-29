#include <OverlayUi/Diagnostics.h>
#include "DiagnosticsInternal.h"
#include <algorithm>
namespace OverlayUi
{
void Diagnostics_t::Record(DiagnosticKind_e kind, std::string view, std::string pointer, std::string message) noexcept
{
    try
    {
        std::lock_guard<std::mutex> lock(_Mutex);
        _LastErrors[view] = {kind, view, pointer, message, std::chrono::system_clock::now()};
        if (!_Capacity)
            return;
        // Deduplicate the same active observation even when other errors interleave.
        auto same = [&](const DiagnosticEntry_t &e) { return e.Kind == kind && e.ViewId == view && e.Pointer == pointer && e.Message == message; };
        if (kind == DiagnosticKind_e::Binding && std::any_of(_Entries.begin(), _Entries.end(), same))
            return;
        if (_Entries.size() == _Capacity)
            _Entries.pop_front();
        _Entries.push_back({kind, std::move(view), std::move(pointer), std::move(message), std::chrono::system_clock::now()});
    }
    catch (...)
    {
    }
}
std::vector<DiagnosticEntry_t> Diagnostics_t::Entries() const
{
    std::lock_guard<std::mutex> lock(_Mutex);
    return {_Entries.begin(), _Entries.end()};
}
std::vector<DiagnosticEntry_t> Diagnostics_t::LastErrors() const
{
    std::lock_guard<std::mutex> lock(_Mutex);
    std::vector<DiagnosticEntry_t> result;
    for (const auto &entry : _LastErrors)
        result.push_back(entry.second);
    return result;
}
} // namespace OverlayUi

namespace OverlayUi
{
namespace Details
{
thread_local Diagnostics_t *journal    = nullptr;
thread_local const std::string *viewId = nullptr;
DiagnosticScope::DiagnosticScope(Diagnostics_t &j, const std::string &v) noexcept
    : PreviousJournal(journal)
    , PreviousView(viewId)
{
    journal = &j;
    viewId  = &v;
}
DiagnosticScope::~DiagnosticScope()
{
    journal = PreviousJournal;
    viewId  = PreviousView;
}
void ReportBindingDiagnostic(const std::string &pointer, const std::string &message) noexcept
{
    try
    {
        if (journal && viewId)
            journal->Record(DiagnosticKind_e::Binding, *viewId, pointer, message);
    }
    catch (...)
    {
    }
}
} // namespace Details
} // namespace OverlayUi
