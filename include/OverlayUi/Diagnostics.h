#pragma once
#include <OverlayUi/Control.h>
#include <OverlayUi/ViewStore.h>
#include <chrono>
#include <deque>
#include <mutex>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace OverlayUi
{
enum class DiagnosticKind_e
{
    Load,
    Binding
};
struct DiagnosticEntry_t
{
    DiagnosticKind_e Kind;
    std::string ViewId, Pointer, Message;
    std::chrono::system_clock::time_point Timestamp;
};
enum class ViewStatus_e
{
    Displayed,
    Hidden,
    Error
};
struct ViewDescription_t
{
    std::string Id;
    std::vector<ViewLayer_e> Layers;
    std::optional<ViewLayer_e> ActiveLayer;
    ViewStatus_e Status = ViewStatus_e::Hidden;
    std::optional<DiagnosticEntry_t> LastError;
};
// Thread-safe bounded journal. Consecutive identical observations are coalesced.
class Diagnostics_t
{
  public:
    explicit Diagnostics_t(size_t capacity = 256)
        : _Capacity(capacity)
    {
    }
    void Record(DiagnosticKind_e kind, std::string view, std::string pointer, std::string message) noexcept;
    std::vector<DiagnosticEntry_t> Entries() const;
    // Per-view last error metadata survives journal eviction.
    std::vector<DiagnosticEntry_t> LastErrors() const;

  private:
    size_t _Capacity;
    mutable std::mutex _Mutex;
    std::deque<DiagnosticEntry_t> _Entries;
    std::map<std::string, DiagnosticEntry_t> _LastErrors;
};
} // namespace OverlayUi
