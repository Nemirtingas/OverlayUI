#pragma once
#include <OverlayUi/Diagnostics.h>
namespace OverlayUi
{
namespace Details
{
struct DiagnosticScope
{
    DiagnosticScope(Diagnostics_t &journal, const std::string &view) noexcept;
    ~DiagnosticScope();
    Diagnostics_t *PreviousJournal;
    const std::string *PreviousView;
};
void ReportBindingDiagnostic(const std::string &pointer, const std::string &message) noexcept;
} // namespace Details
} // namespace OverlayUi
