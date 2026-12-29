#pragma once
#include <OverlayUi/UiHost.h>
namespace OverlayUi
{
// Keep the model alive while registered, and destroy it before the host.
class DiagnosticsViewModel_t : public ViewModel_t
{
  public:
    explicit DiagnosticsViewModel_t(UiHost_t &host)
    {
        Property("ViewCount", [&host] { return static_cast<int>(host.DescribeViews().size()); });
        Property("ErrorCount", [&host] { return static_cast<int>(host.Diagnostics().Entries().size()); });
        Property(
            "LastError",
            [&host]
            {
                auto entries = host.Diagnostics().Entries();
                return entries.empty() ? std::string("No errors") : entries.back().ViewId + ": " + entries.back().Message;
            });
    }
};
} // namespace OverlayUi
