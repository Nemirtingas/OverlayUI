#include <OverlayUi/DiskViewSource.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/Log.h>
#include <OverlayUi/UiQueue.h>
#include <OverlayUi/ViewStore.h>
#include <condition_variable>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <mutex>
#include <thread>

namespace OverlayUi
{
namespace
{

std::string LowerAscii(std::string text)
{
    for (char &c : text)
        if (c >= 'A' && c <= 'Z')
            c = static_cast<char>(c - 'A' + 'a');
    return text;
}

} // namespace

struct DiskViewSource_t::State : std::enable_shared_from_this<State>
{
    struct Stamp
    {
        std::filesystem::file_time_type time;
        uintmax_t size;
    };
    UiHost_t &host;
    UiQueue_t &queue;
    std::filesystem::path directory;
    LoadLimits_t limits;
    std::mutex mutex;
    std::condition_variable cv;
    bool stopped = false, pending = true;
    TimerHandle_t timer;
    std::thread worker;
    std::map<std::string, Stamp> files;
    // The files ignored because of the case of their extension, already reported (again once they are gone and back).
    std::set<std::string> reportedExtensions;
    State(UiHost_t &h, UiQueue_t &q, std::filesystem::path p, bool r)
        : host(h)
        , queue(q)
        , directory(std::move(p))
        , limits(h.LoadLimits())
    {
        (void)r;
    }
    void Schedule()
    {
        auto weak = weak_from_this();
        timer     = queue.PostDelayed(
            1000,
            [weak]
            {
                if (auto s = weak.lock())
                    s->Tick();
            });
    }
    void Tick()
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (stopped)
            return;
        pending = true;
        cv.notify_one();
        Schedule();
    }
    void Scan()
    {
        std::error_code ec;
        bool exists = std::filesystem::exists(directory, ec);
        if (ec)
            return;
        std::map<std::string, Stamp> found;
        std::set<std::string> wrongExtensions;
        if (exists)
        {
            std::filesystem::directory_iterator it(directory, ec), end;
            if (ec)
                return;
            for (; it != end; it.increment(ec))
            {
                if (ec)
                    return;
                const auto &entry = *it;
                if (!entry.is_regular_file(ec))
                {
                    if (ec)
                        return;
                    continue;
                }
                auto path = entry.path();
                if (path.extension() != ".json")
                {
                    // Names are compared exactly, on every system: "Overlay.JSON" is not read. Windows does not tell the cases apart, so say it.
                    const std::string name = path.filename().u8string();
                    if (LowerAscii(path.extension().u8string()) == ".json")
                    {
                        if (reportedExtensions.count(name) == 0)
                            OVERLAYUI_WARN("Disk file %s ignored: the extension must be exactly .json", name.c_str());
                        wrongExtensions.insert(name);
                    }
                    continue;
                }
                auto time = entry.last_write_time(ec);
                if (ec)
                    return;
                auto size = entry.file_size(ec);
                if (ec)
                    return;
                found.emplace(path.filename().u8string(), Stamp{time, size});
            }
            if (ec)
                return;
        }
        reportedExtensions = std::move(wrongExtensions);

        // The ids of the views, read once per scan that loads a file: a name that differs from one of them only by its case is reported.
        std::optional<std::vector<std::string>> viewIds;
        const auto reportCase = [&](const std::string &file)
        {
            if (file != "Styles.json" && LowerAscii(file) == "styles.json")
            {
                OVERLAYUI_WARN("Disk file %s is not the style sheet: its name must be exactly Styles.json", file.c_str());
                return;
            }
            if (!viewIds)
            {
                auto frame = queue.EnterFrame();
                viewIds    = queue.IsStopped() ? std::vector<std::string>() : host.ViewIds();
            }
            const std::string id = std::filesystem::u8path(file).stem().u8string();
            for (const std::string &view : *viewIds)
            {
                if (view != id && LowerAscii(view) == LowerAscii(id))
                {
                    OVERLAYUI_WARN("Disk view %s does not replace the view %s: the file must be named exactly %s.json", file.c_str(), view.c_str(), view.c_str());
                    break;
                }
            }
        };

        std::vector<std::string> unreadable;
        for (const auto &item : found)
        {
            auto old = files.find(item.first);
            if (old != files.end() && old->second.time == item.second.time && old->second.size == item.second.size)
                continue;
            if (old == files.end())
                reportCase(item.first);
            if (item.second.size > limits.MaxDocumentBytes)
            {
                OVERLAYUI_WARN("Disk document too large: %s", item.first.c_str());
                continue;
            }
            std::ifstream input(directory / std::filesystem::u8path(item.first), std::ios::binary);
            if (!input)
            {
                unreadable.push_back(item.first);
                continue;
            }
            std::string content(static_cast<size_t>(item.second.size), '\0');
            input.read(content.data(), static_cast<std::streamsize>(content.size()));
            if (input.gcount() != static_cast<std::streamsize>(content.size()) || input.peek() != std::char_traits<char>::eof() || input.bad())
            {
                unreadable.push_back(item.first);
                continue;
            }
            if (item.first == "Styles.json")
            {
                auto document = ParseJsonDocument(content, limits);
                if (document.Ok)
                {
                    auto frame = queue.EnterFrame();
                    if (!queue.IsStopped() && !host.SetGlobalStyles(document.Document).Ok())
                        OVERLAYUI_WARN("Invalid disk style sheet: %s", item.first.c_str());
                }
                else
                    OVERLAYUI_WARN("Invalid disk style sheet: %s", item.first.c_str());
            }
            else
            {
                auto id = std::filesystem::u8path(item.first).stem().u8string();
                if (!host.ViewStore().SetView(id, ViewLayer_e::Disk, content).Ok)
                    OVERLAYUI_WARN("Invalid disk view: %s", item.first.c_str());
            }
        }
        for (const auto &item : files)
            if (!found.count(item.first))
            {
                if (item.first == "Styles.json")
                {
                    auto frame = queue.EnterFrame();
                    if (!queue.IsStopped())
                        host.ClearGlobalStyles();
                }
                else
                    host.ViewStore().ClearView(std::filesystem::u8path(item.first).stem().u8string(), ViewLayer_e::Disk);
            }
        for (const auto &name : unreadable)
        {
            auto old = files.find(name);
            if (old == files.end())
                found.erase(name);
            else
                found[name] = old->second;
        }
        files = std::move(found);
    }
    void Run() noexcept
    {
        try
        {
            std::unique_lock<std::mutex> lock(mutex);
            while (!stopped)
            {
                cv.wait(lock, [this] { return stopped || pending; });
                if (stopped)
                    break;
                pending = false;
                lock.unlock();
                try
                {
                    Scan();
                }
                catch (...)
                {
                    queue.ReportError("Disk view scan failed");
                }
                lock.lock();
            }
        }
        catch (...)
        {
            queue.ReportError("Disk view worker failed");
        }
    }
};
DiskViewSource_t::DiskViewSource_t(UiHost_t &host, UiQueue_t &queue, std::filesystem::path directory, bool hotReload)
    : _State(std::make_shared<State>(host, queue, std::move(directory), hotReload))
{
    auto s = _State;
    if (hotReload)
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        s->Schedule();
    }
    s->worker = std::thread([s] { s->Run(); });
}
DiskViewSource_t::~DiskViewSource_t()
{
    Stop();
}
void DiskViewSource_t::Stop() noexcept
{
    auto s = std::move(_State);
    if (!s)
        return;
    {
        std::lock_guard<std::mutex> lock(s->mutex);
        s->stopped = true;
        s->timer.Cancel();
    }
    s->cv.notify_one();
    if (s->worker.joinable())
        s->worker.join();
}
} // namespace OverlayUi
