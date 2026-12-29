#pragma once
#include <filesystem>
#include <memory>

namespace OverlayUi
{
class UiHost_t;
class UiQueue_t;
// Stop outside the queue, before destroying either the host or the queue.
class DiskViewSource_t
{
  public:
    DiskViewSource_t(UiHost_t &host, UiQueue_t &queue, std::filesystem::path directory, bool hotReload = true);
    ~DiskViewSource_t();
    DiskViewSource_t(const DiskViewSource_t &)            = delete;
    DiskViewSource_t &operator=(const DiskViewSource_t &) = delete;
    void Stop() noexcept;

  private:
    struct State;
    std::shared_ptr<State> _State;
};
} // namespace OverlayUi
