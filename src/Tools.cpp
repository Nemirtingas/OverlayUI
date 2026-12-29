/*
 * Copyright (C) Nemirtingas
 * This file is part of the overlay ui project
 *
 * The overlay ui project is free software; you can redistribute it
 * and/or modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * The overlay ui project is distributed in the hope that it will be
 * useful, but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with the overlay ui project; if not, see
 * <http://www.gnu.org/licenses/>.
 */
#include <OverlayUi/Tools.h>
#include <OverlayUi/UiHost.h>
#include <OverlayUi/Path.h>
#include <OverlayUi/Style.h>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#endif
#include <utility>

namespace OverlayUi
{
namespace
{
// Ordered: the members of a document keep their order (a later style rule wins over an earlier one of the same specificity).
using Json = nlohmann::ordered_json;

// The registry owns this service. Workers never wait for the UI queue; queued
// completions retain only State, which is invalidated before the host can die.
struct SaveState
{
    std::mutex Mutex;
    UiHost_t *Host = nullptr;
    bool Pending   = false;
    std::string Result;
    std::string Id;
};
struct SaveService
{
    std::shared_ptr<SaveState> State = std::make_shared<SaveState>();
    std::thread Worker;
    explicit SaveService(UiHost_t &host) { State->Host = &host; }
    ~SaveService()
    {
        {
            std::lock_guard<std::mutex> lock(State->Mutex);
            State->Host = nullptr;
        }
        if (Worker.joinable())
            Worker.join();
    }
};
bool SafeViewId(const std::string &id)
{
    if (id.empty() || id.size() > 120)
        return false;
    for (unsigned char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    std::string upper = id;
    std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (upper == "STYLES")
        return false;
    if (upper == "CON" || upper == "PRN" || upper == "AUX" || upper == "NUL")
        return false;
    if (upper.size() == 4 && (upper.substr(0, 3) == "COM" || upper.substr(0, 3) == "LPT") && upper[3] >= '1' && upper[3] <= '9')
        return false;
    return true;
}
// Create the temporary save file exclusively: never overwrite an existing file.
// C++17 streams have no exclusive-create mode; exists() followed by open would race.
// C++23 migration: replace the native create/write/close branches with std::ofstream
// opened with std::ios::out | std::ios::binary | std::ios::noreplace, check both write
// and close for failure, and keep the cleanup below. noreplace preserves exclusivity,
// but does not specify POSIX 0600 permissions: retain native creation if owner-only
// permissions must also be guaranteed from the instant the file is created.
bool WriteNewFile(const std::filesystem::path &path, const std::string &content)
{
#ifdef _WIN32
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return false;
    DWORD count = 0;
    bool ok     = content.size() <= MAXDWORD && WriteFile(file, content.data(), static_cast<DWORD>(content.size()), &count, nullptr) && count == content.size();
    ok          = CloseHandle(file) && ok;
#else
    int file = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (file < 0)
        return false;
    size_t offset = 0;
    while (offset < content.size())
    {
        auto count = write(file, content.data() + offset, content.size() - offset);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0)
            break;
        offset += static_cast<size_t>(count);
    }
    bool ok = offset == content.size();
    ok      = close(file) == 0 && ok;
#endif
    if (!ok)
    {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    return ok;
}

// Writes `content` to `<directory>/<name>` through a temporary file of the same directory, then replaces the target: a reader sees the old file or the
// new one, never a part. Throws std::runtime_error with the reason.
void SaveFileAtomically(const std::string &directory, const std::string &name, const std::string &content)
{
    namespace fs = std::filesystem;
    static std::atomic<unsigned long long> serial{0};
    auto dir = fs::u8path(directory);
    if (!fs::is_directory(dir))
        throw std::runtime_error("Override directory unavailable");
    auto target = dir / fs::u8path(name);
    auto temp   = dir / fs::u8path(name + ".tmp-" + std::to_string(++serial));
    if (fs::exists(temp) || fs::is_symlink(target))
        throw std::runtime_error("Unsafe save path");
    if (!WriteNewFile(temp, content))
        throw std::runtime_error("Save write failed");
#ifdef _WIN32
    if (!MoveFileExW(temp.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
    {
        fs::remove(temp);
        throw std::runtime_error("Save replace failed");
    }
#else
    std::error_code ec;
    fs::rename(temp, target, ec);
    if (ec)
    {
        fs::remove(temp);
        throw std::runtime_error("Save replace failed");
    }
#endif
}
Json DescribeMembers(const std::vector<MemberInfo_t> &members)
{
    Json result = Json::array();
    for (const auto &member : members)
    {
        Json item = {{"name", member.Name}, {"type", ToString(member.Type)}, {"readOnly", member.ReadOnly}};
        if (!member.ElementMembers.empty())
            item["members"] = DescribeMembers(member.ElementMembers);
        result.push_back(std::move(item));
    }
    return result;
}

Json ReadValue(const Value_t &value, size_t offset, size_t limit, size_t depth, size_t &budget)
{
    if (depth > 8 || budget == 0)
        return nullptr;
    --budget;
    switch (value.Type())
    {
        case ValueType_e::Bool: return value.AsBool();
        case ValueType_e::Int: return value.AsInt();
        case ValueType_e::Double: return value.AsDouble();
        case ValueType_e::String: return value.AsString();
        case ValueType_e::ViewModel:
        {
            Json result  = Json::object();
            auto *model  = value.AsViewModel();
            size_t count = 0, included = 0;
            for (const auto &member : model->Members())
            {
                if (member.Kind == MemberKind_e::Command)
                    continue;
                if (count++ < offset || included >= limit || budget == 0)
                    continue;
                auto got = model->Get(member.Name);
                if (got.Ok())
                {
                    result[member.Name] = ReadValue(got.Value, 0, limit, depth + 1, budget);
                    ++included;
                }
            }
            return Json{{"members", std::move(result)}, {"total", count}, {"offset", offset}, {"truncated", offset < count && count - offset > included}};
        }
        case ValueType_e::List:
        {
            auto *list         = value.AsList();
            const size_t count = list->Count();
            Json items         = Json::array();
            for (size_t i = offset; i < count && i - offset < limit && budget; ++i)
                items.push_back(ReadValue(list->At(i), 0, limit, depth + 1, budget));
            const bool truncated = offset < count && count - offset > items.size();
            return Json{{"items", std::move(items)}, {"total", count}, {"offset", offset}, {"truncated", truncated}};
        }
        default: return nullptr;
    }
}

void FlattenTree(const ControlSnapshot_t &node, Json &items, size_t depth)
{
    Json properties = Json::array();
    for (const auto &property : node.Properties)
    {
        size_t budget = 1;
        properties.push_back({{"name", property.Name}, {"bound", property.IsBound}, {"value", ReadValue(property.Value, 0, 1, 0, budget)}});
    }
    items.push_back(
        {{"type", node.Type},
         {"name", node.Name},
         {"origin", node.Origin},
         {"visible", node.Visible},
         {"depth", depth},
         {"lastDrawnFrame", node.LastDrawnFrame},
         {"rect", {{"x", node.LastRect.Min.x}, {"y", node.LastRect.Min.y}, {"width", node.LastRect.Width()}, {"height", node.LastRect.Height()}}},
         {"properties", std::move(properties)}});
    for (const auto &child : node.Children)
        FlattenTree(child, items, depth + 1);
}

Json Page(const Json &items, size_t offset, size_t limit)
{
    Json result = Json::array();
    for (size_t i = offset; i < items.size() && i - offset < limit; ++i)
        result.push_back(items[i]);
    return {{"items", std::move(result)}, {"total", items.size()}, {"offset", offset}};
}

const char *LayerName(ViewLayer_e layer)
{
    switch (layer)
    {
        case ViewLayer_e::Embedded: return "Embedded";
        case ViewLayer_e::Disk: return "Disk";
        default: return "Runtime";
    }
}

// One reference token of a JSON pointer (RFC 6901): "~" and "/" are escaped.
std::string PointerToken(const std::string &key)
{
    std::string token;
    for (char c : key)
    {
        if (c == '~')
            token += "~0";
        else if (c == '/')
            token += "~1";
        else
            token += c;
    }
    return token;
}

// A control of a view document is an object with a string Type.
bool IsControlNode(const Json &node)
{
    if (!node.is_object())
        return false;
    auto type = node.find("Type");
    return type != node.end() && type->is_string();
}

// The JSON pointers of the controls whose Name is `name`. Style blocks hold declarations, never controls.
void FindNamedControls(const Json &node, const std::string &name, const std::string &pointer, std::vector<std::string> &found)
{
    if (node.is_object())
    {
        if (IsControlNode(node))
        {
            auto member = node.find("Name");
            if (member != node.end() && member->is_string() && member->get<std::string>() == name)
                found.push_back(pointer);
        }
        for (auto it = node.begin(); it != node.end(); ++it)
            if (it.key() != "Style" && it.key() != "Styles")
                FindNamedControls(it.value(), name, pointer + "/" + PointerToken(it.key()), found);
    }
    else if (node.is_array())
    {
        for (size_t i = 0; i < node.size(); ++i)
            FindNamedControls(node[i], name, pointer + "/" + std::to_string(i), found);
    }
}

Json OutlineMembers(const Json &node, const std::string &pointer, size_t depth);

// A value under an outlined node: a control below the kept depth becomes a stub that says where it is.
Json OutlineValue(const Json &value, const std::string &pointer, size_t depth)
{
    if (IsControlNode(value))
    {
        if (depth > 0)
            return OutlineMembers(value, pointer, depth - 1);
        Json stub = {{"Type", value["Type"]}};
        auto name = value.find("Name");
        if (name != value.end())
            stub["Name"] = *name;
        stub["$pointer"] = pointer;
        return stub;
    }
    if (value.is_object() || value.is_array())
        return OutlineMembers(value, pointer, depth);
    return value;
}

// The node with the controls more than `depth` levels below it replaced by stubs; everything else (properties, styles, bindings) is kept.
Json OutlineMembers(const Json &node, const std::string &pointer, size_t depth)
{
    if (node.is_array())
    {
        Json result = Json::array();
        for (size_t i = 0; i < node.size(); ++i)
            result.push_back(OutlineValue(node[i], pointer + "/" + std::to_string(i), depth));
        return result;
    }
    Json result = Json::object();
    for (auto it = node.begin(); it != node.end(); ++it)
        result[it.key()] = OutlineValue(it.value(), pointer + "/" + PointerToken(it.key()), depth);
    return result;
}

// Resolves the "pointer" or "name" argument of a tool in a view document. Empty pointer: the whole document.
std::string ResolveViewNode(const Json &document, const Json &args, std::string &error)
{
    const bool hasPointer = args.contains("pointer"), hasName = args.contains("name");
    if (hasPointer && hasName)
    {
        error = "Give pointer or name, not both";
        return {};
    }
    if (hasPointer)
    {
        if (!args["pointer"].is_string())
        {
            error = "Invalid pointer";
            return {};
        }
        const auto pointer = args["pointer"].get<std::string>();
        try
        {
            if (!document.contains(Json::json_pointer(pointer)))
                error = "No member at pointer " + pointer;
        }
        catch (const nlohmann::json::exception &)
        {
            error = "Invalid pointer " + pointer;
        }
        return pointer;
    }
    if (hasName)
    {
        if (!args["name"].is_string() || args["name"].get<std::string>().empty())
        {
            error = "Invalid name";
            return {};
        }
        std::vector<std::string> found;
        FindNamedControls(document, args["name"].get<std::string>(), "", found);
        if (found.empty())
            error = "No control named " + args["name"].get<std::string>();
        else if (found.size() > 1)
        {
            error = "Several controls are named " + args["name"].get<std::string>() + ", use a pointer:";
            for (const auto &pointer : found)
                error += " " + pointer;
        }
        return found.empty() ? std::string() : found.front();
    }
    return {};
}

Json PublicDiagnostic(const DiagnosticEntry_t &entry)
{
    return {
        {"view", entry.ViewId},
        {"pointer", entry.Pointer},
        {"message", entry.Message},
        {"kind", entry.Kind == DiagnosticKind_e::Load ? "load" : "binding"},
        {"timestampMs", std::chrono::duration_cast<std::chrono::milliseconds>(entry.Timestamp.time_since_epoch()).count()}};
}

} // namespace
bool ToolRegistry_t::Add(std::string name, std::string description, std::string schema, std::function<ToolResult_t(std::string_view)> function) noexcept
{
    try
    {
        if (name.empty() || !function || std::any_of(_Tools.begin(), _Tools.end(), [&](const Tool_t &tool) { return tool.Name == name; }))
            return false;
        _Tools.push_back({std::move(name), std::move(description), std::move(schema), std::move(function)});
        return true;
    }
    catch (...)
    {
        return false;
    }
}

ToolResult_t ToolRegistry_t::Call(std::string_view name, std::string_view arguments) const noexcept
{
    try
    {
        for (const auto &tool : _Tools)
            if (tool.Name == name)
                return tool.Function(arguments);
        return {false, "Unknown tool"};
    }
    catch (...)
    {
        return {false, "Tool execution failed"};
    }
}

bool RegisterUiTools(UiHost_t &host, ToolRegistry_t &registry, UiToolsOptions_t options) noexcept
{
    try
    {
        if (options.MaxResponseBytes < 128 || options.MaxResponseBytes > 1048576 || options.MaxPageSize == 0 || options.MaxPageSize > 1000)
            return false;
        std::vector<const char *> names = {
            "ui_list_views",
            "ui_get_view",
            "ui_view_tree",
            "ui_list_controls",
            "ui_list_viewmodels",
            "ui_read_viewmodel",
            "ui_diagnostics",
            "ui_get_styles",
            "ui_list_style_properties",
            "ui_get_paths"};
        if (options.AllowWrite)
        {
            names.insert(names.end(), {"ui_set_view", "ui_patch_view", "ui_remove_view", "ui_set_overlay_open", "ui_set_styles", "ui_patch_styles", "ui_clear_styles"});
            if (options.AllowSave)
                names.insert(names.end(), {"ui_save_view", "ui_save_styles"});
        }
        for (const char *name : names)
            for (const auto &existing : registry.Tools())
                if (existing.Name == name)
                    return false;
        auto saveService      = std::make_shared<SaveService>(host);
        auto styleSaveService = std::make_shared<SaveService>(host);
        for (const char *name : names)
        {
            std::string toolName(name);
            auto call = [&host, options, toolName, saveService, styleSaveService](std::string_view text) -> ToolResult_t
            {
                try
                {
                    if (text.size() > 65536)
                        return {false, "Arguments exceed size limit"};
                    Json args = Json::parse(text.begin(), text.end());
                    if (!args.is_object())
                        return {false, "Arguments must be an object"};
                    for (auto it = args.begin(); it != args.end(); ++it)
                    {
                        const auto &key    = it.key();
                        const bool allowed = key == "offset" || key == "limit" ||
                                             (key == "id" && (toolName == "ui_get_view" || toolName == "ui_get_paths" || toolName == "ui_view_tree" || toolName == "ui_set_view" ||
                                                              toolName == "ui_patch_view" || toolName == "ui_remove_view" || toolName == "ui_save_view")) ||
                                             (key == "document" && toolName == "ui_set_view") ||
                                             (key == "patch" && (toolName == "ui_patch_view" || toolName == "ui_patch_styles")) ||
                                             (key == "sheet" && toolName == "ui_set_styles") || (key == "open" && toolName == "ui_set_overlay_open") ||
                                             ((key == "layer" || key == "depth") && toolName == "ui_get_view") ||
                                             ((key == "pointer" || key == "name") && (toolName == "ui_get_view" || toolName == "ui_patch_view")) ||
                                             (key == "revision" && (toolName == "ui_set_view" || toolName == "ui_patch_view")) ||
                                             (key == "selector" && toolName == "ui_get_styles") || ((key == "name" || key == "path") && toolName == "ui_read_viewmodel");
                        if (!allowed)
                            return {false, "Unknown argument: " + key};
                    }
                    size_t offset = 0, limit = options.MaxPageSize;
                    for (const auto *key : {"offset", "limit"})
                        if (args.contains(key) && (!args[key].is_number_unsigned() || args[key].get<uint64_t>() > SIZE_MAX))
                            return {false, std::string("Invalid ") + key};
                    if (args.contains("offset"))
                        offset = args["offset"].get<size_t>();
                    if (args.contains("limit"))
                        limit = args["limit"].get<size_t>();
                    if (!limit || limit > options.MaxPageSize)
                        return {false, "Invalid limit"};
                    auto stringArg = [&](const char *key, bool required) -> std::string
                    {
                        if (!args.contains(key) && !required)
                            return {};
                        if (!args.contains(key) || !args[key].is_string())
                            throw std::invalid_argument(std::string("Invalid ") + key);
                        return args[key].get<std::string>();
                    };
                    Json result;
                    if (toolName == "ui_set_view" || toolName == "ui_patch_view")
                    {
                        auto scope = host.Queue().EnterFrame();
                        auto id    = stringArg("id", true);
                        if (id.empty())
                            return {false, "Invalid id"};
                        // revision: the change applies only to the displayed document the caller read (ui_get_view), so that a pointer still designates
                        // the control it was read from.
                        auto source = host.ViewStore().GetViewSource(id);
                        if (args.contains("revision"))
                        {
                            if (!args["revision"].is_number_unsigned())
                                return {false, "Invalid revision"};
                            if (!source || source->Revision != args["revision"].get<uint64_t>())
                                return {
                                    false,
                                    "Revision mismatch: the displayed document is now revision " + (source ? std::to_string(source->Revision) : std::string("none")) +
                                        "; read it again"};
                        }
                        Json document;
                        if (toolName == "ui_set_view")
                        {
                            if (!args.contains("document") || !args["document"].is_object())
                                return {false, "Invalid document"};
                            document = args["document"];
                        }
                        else
                        {
                            if (!args.contains("patch") || !args["patch"].is_array())
                                return {false, "Invalid patch"};
                            if (!source || source->Text.empty())
                                return {false, "View source unavailable"};
                            document = Json::parse(source->Text);
                            // pointer / name: the paths of the operations are relative to that node, which limits the change to it.
                            std::string error;
                            const auto base = ResolveViewNode(document, args, error);
                            if (!error.empty())
                                return {false, error};
                            Json patch = args["patch"];
                            for (auto &operation : patch)
                            {
                                if (!operation.is_object())
                                    return {false, "Invalid patch"};
                                for (const char *member : {"path", "from"})
                                {
                                    if (!operation.contains(member))
                                        continue;
                                    if (!operation[member].is_string())
                                        return {false, "Invalid patch"};
                                    const auto path = operation[member].get<std::string>();
                                    if (!path.empty() && path[0] != '/')
                                        return {false, std::string("Invalid patch: ") + member + " must be a JSON pointer"};
                                    operation[member] = base + path;
                                }
                            }
                            try
                            {
                                document = document.patch(patch);
                            }
                            catch (const nlohmann::json::exception &e)
                            {
                                return {false, std::string("Patch failed, nothing changed: ") + e.what()};
                            }
                        }
                        auto loaded = host.ViewStore().SetView(id, ViewLayer_e::Runtime, document.dump());
                        if (!loaded.Ok)
                        {
                            Json errors = Json::array();
                            for (const auto &error : loaded.Errors)
                                errors.push_back({{"pointer", error.Pointer}, {"message", error.Message}});
                            return {false, Json({{"message", loaded.Message}, {"errors", errors}}).dump()};
                        }
                        // The revision of the new Runtime document: the next ui_patch_view can chain on it without reading the view again.
                        auto written = host.ViewStore().GetViewSource(id, ViewLayer_e::Runtime);
                        result       = {{"ok", true}, {"revision", written ? Json(written->Revision) : Json(nullptr)}};
                    }
                    else if (toolName == "ui_remove_view")
                    {
                        if (!host.ViewStore().ClearView(stringArg("id", true), ViewLayer_e::Runtime))
                            return {false, "Runtime view not found or fallback invalid"};
                        result = {{"ok", true}};
                    }
                    else if (toolName == "ui_set_overlay_open")
                    {
                        if (!args.contains("open") || !args["open"].is_boolean())
                            return {false, "Invalid open"};
                        host.RequestOpen(args["open"].get<bool>());
                        result = {{"ok", true}};
                    }
                    else if (toolName == "ui_save_view")
                    {
                        auto id = stringArg("id", true);
                        if (!SafeViewId(id) || options.OverrideDirectory.empty())
                            return {false, "Invalid id or override directory"};
                        auto state = saveService->State;
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            if (state->Pending)
                                return {false, "Save in progress"};
                            if (!state->Result.empty() && state->Id == id)
                            {
                                auto previous = std::move(state->Result);
                                state->Result.clear();
                                if (previous != "ok")
                                    return {false, previous};
                                return {true, R"({"saved":true})"};
                            }
                        }
                        auto source = host.ViewStore().GetViewSource(id, ViewLayer_e::Runtime);
                        if (!source || source->Text.empty())
                            return {false, "Runtime view not found"};
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            state->Pending = true;
                            state->Id      = id;
                            state->Result.clear();
                        }
                        auto directory = options.OverrideDirectory;
                        auto content   = source->Text;
                        auto revision  = source->Revision;
                        try
                        {
                            if (saveService->Worker.joinable())
                                saveService->Worker.join();
                            saveService->Worker = std::thread(
                                [state, id, directory, content, revision]
                                {
                                    std::string error;
                                    try
                                    {
                                        SaveFileAtomically(directory, id + ".json", content);
                                    }
                                    catch (const std::exception &e)
                                    {
                                        error = e.what();
                                    }
                                    catch (...)
                                    {
                                        error = "Save failed";
                                    }
                                    std::lock_guard<std::mutex> lock(state->Mutex);
                                    if (!state->Host)
                                        return;
                                    auto *host = state->Host;
                                    if (!host->Queue().Post(
                                            [state, id, content, revision, error]
                                            {
                                                std::lock_guard<std::mutex> guard(state->Mutex);
                                                if (!state->Host)
                                                    return;
                                                auto &store        = state->Host->ViewStore();
                                                std::string result = error;
                                                if (result.empty())
                                                {
                                                    auto disk = store.SetView(id, ViewLayer_e::Disk, content);
                                                    if (!disk.Ok)
                                                        result = "Disk layer update failed";
                                                    else
                                                    {
                                                        auto current = store.GetViewSource(id, ViewLayer_e::Runtime);
                                                        if (!current || current->Revision != revision)
                                                            result = "Runtime changed during save";
                                                        else if (!store.ClearView(id, ViewLayer_e::Runtime))
                                                            result = "Runtime layer removal failed";
                                                    }
                                                }
                                                state->Result  = result.empty() ? "ok" : result;
                                                state->Pending = false;
                                            }))
                                    {
                                        state->Pending = false;
                                        state->Result  = "UI queue stopped";
                                    }
                                });
                        }
                        catch (...)
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            state->Pending = false;
                            throw;
                        }
                        result = {{"pending", true}};
                    }
                    else if (toolName == "ui_get_paths")
                    {
                        // Where the files of the views and of the theme are read from and saved to, for an agent that writes them itself.
                        namespace fs  = std::filesystem;
                        const auto id = stringArg("id", false);
                        if (!id.empty() && !SafeViewId(id))
                            return {false, "Invalid id"};
                        if (options.OverrideDirectory.empty())
                        {
                            result = {{"directory", nullptr}, {"exists", false}, {"loaded", false}, {"hotReload", false}, {"canSave", false}};
                        }
                        else
                        {
                            const fs::path directory = fs::u8path(options.OverrideDirectory);
                            std::error_code error;
                            const bool exists = fs::is_directory(directory, error);
                            result            = {
                                {"directory", directory.generic_u8string()},
                                {"exists", exists},
                                {"loaded", options.OverrideLoaded},
                                {"hotReload", options.OverrideLoaded && options.OverrideHotReload},
                                {"canSave", options.AllowWrite && options.AllowSave},
                                {"viewFile", (directory / "<Id>.json").generic_u8string()},
                                {"stylesFile", (directory / "Styles.json").generic_u8string()}};
                            if (!id.empty())
                                result["viewFile"] = (directory / fs::u8path(id + ".json")).generic_u8string();
                        }
                    }
                    else if (toolName == "ui_get_styles")
                    {
                        // The members keep their order: a later rule wins over an earlier one of the same specificity.
                        const std::string &source = host.GlobalStylesSource();
                        if (args.contains("selector"))
                        {
                            // One rule, by its selector exactly as written in the sheet ("Button.danger", "Text, .muted"), with its position.
                            const auto selector = stringArg("selector", true);
                            const Json sheet    = source.empty() ? Json::object() : Json::parse(source);
                            size_t index        = 0;
                            for (auto it = sheet.begin(); it != sheet.end(); ++it, ++index)
                                if (it.key() == selector)
                                {
                                    result = {{"selector", selector}, {"index", index}, {"count", sheet.size()}, {"rule", it.value()}};
                                    break;
                                }
                            if (result.is_null())
                            {
                                std::string known;
                                for (auto it = sheet.begin(); it != sheet.end() && known.size() < 1024; ++it)
                                    known += (known.empty() ? " " : ", ") + it.key();
                                return {false, "No rule with selector " + selector + (known.empty() ? std::string("; the sheet is empty") : "; selectors:" + known)};
                            }
                        }
                        else
                        {
                            std::string output = "{\"sheet\":" + (source.empty() ? std::string("null") : Json::parse(source).dump()) + "}";
                            if (output.size() > options.MaxResponseBytes)
                                return {false, "Response exceeds size limit; read one rule with selector"};
                            return {true, std::move(output)};
                        }
                    }
                    else if (toolName == "ui_list_style_properties")
                    {
                        Json fonts = Json::array();
                        for (const auto &name : host.Fonts().Names())
                            fonts.push_back(name);
                        result = {{"properties", Json::parse(DescribeStyleProperties())["Properties"]}, {"fonts", fonts}};
                    }
                    else if (toolName == "ui_set_styles" || toolName == "ui_patch_styles")
                    {
                        Json sheet;
                        if (toolName == "ui_set_styles")
                        {
                            if (!args.contains("sheet") || !args["sheet"].is_object())
                                return {false, "Invalid sheet"};
                            sheet = args["sheet"];
                        }
                        else
                        {
                            // A JSON Patch on the sheet in use (an empty one when there is none). A new rule ("add") goes last, so it wins over the
                            // earlier rules of the same specificity.
                            if (!args.contains("patch") || !args["patch"].is_array())
                                return {false, "Invalid patch"};
                            const std::string &source = host.GlobalStylesSource();
                            try
                            {
                                sheet = (source.empty() ? Json::object() : Json::parse(source)).patch(args["patch"]);
                            }
                            catch (const nlohmann::json::exception &e)
                            {
                                return {false, std::string("Patch failed, the current sheet stays: ") + e.what()};
                            }
                            if (!sheet.is_object())
                                return {false, "Invalid sheet"};
                        }
                        auto loaded = host.SetGlobalStyles(sheet.dump());
                        if (!loaded.Ok())
                        {
                            Json errors = Json::array();
                            for (const auto &error : loaded.Errors)
                                errors.push_back({{"pointer", error.Pointer}, {"message", error.Message}});
                            return {false, Json({{"message", "Style sheet refused; the current sheet stays"}, {"errors", errors}}).dump()};
                        }
                        result = {{"ok", true}};
                    }
                    else if (toolName == "ui_clear_styles")
                    {
                        host.ClearGlobalStyles();
                        result = {{"ok", true}};
                    }
                    else if (toolName == "ui_save_styles")
                    {
                        if (options.OverrideDirectory.empty())
                            return {false, "Invalid override directory"};
                        auto state = styleSaveService->State;
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            if (state->Pending)
                                return {false, "Save in progress"};
                            if (!state->Result.empty())
                            {
                                auto previous = std::move(state->Result);
                                state->Result.clear();
                                if (previous != "ok")
                                    return {false, previous};
                                return {true, R"({"saved":true})"};
                            }
                        }
                        if (host.GlobalStylesSource().empty())
                            return {false, "No global style sheet"};
                        auto content   = Json::parse(host.GlobalStylesSource()).dump(2) + "\n"; // In the order of the rules.
                        auto directory = options.OverrideDirectory;
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            state->Pending = true;
                        }
                        try
                        {
                            if (styleSaveService->Worker.joinable())
                                styleSaveService->Worker.join();
                            // Nothing to apply afterwards: the sheet is already the one in use, and a folder watcher reloads the same file.
                            styleSaveService->Worker = std::thread(
                                [state, directory, content]
                                {
                                    std::string error;
                                    try
                                    {
                                        SaveFileAtomically(directory, "Styles.json", content);
                                    }
                                    catch (const std::exception &e)
                                    {
                                        error = e.what();
                                    }
                                    catch (...)
                                    {
                                        error = "Save failed";
                                    }
                                    std::lock_guard<std::mutex> lock(state->Mutex);
                                    state->Result  = error.empty() ? "ok" : error;
                                    state->Pending = false;
                                });
                        }
                        catch (...)
                        {
                            std::lock_guard<std::mutex> lock(state->Mutex);
                            state->Pending = false;
                            throw;
                        }
                        result = {{"pending", true}};
                    }
                    else if (toolName == "ui_list_views")
                    {
                        Json items = Json::array();
                        for (const auto &view : host.DescribeViews())
                        {
                            Json layers = Json::array();
                            for (auto layer : view.Layers)
                                layers.push_back(LayerName(layer));
                            items.push_back(
                                {{"id", view.Id},
                                 {"layers", layers},
                                 {"active", view.ActiveLayer ? Json(LayerName(*view.ActiveLayer)) : Json(nullptr)},
                                 {"status",
                                  view.Status == ViewStatus_e::Displayed ? "displayed"
                                  : view.Status == ViewStatus_e::Hidden  ? "hidden"
                                                                         : "error"},
                                 {"lastError", view.LastError ? PublicDiagnostic(*view.LastError) : Json(nullptr)}});
                        }
                        result = Page(items, offset, limit);
                    }
                    else if (toolName == "ui_get_view")
                    {
                        auto id    = stringArg("id", true);
                        auto layer = stringArg("layer", false);
                        std::optional<ViewSource_t> source;
                        if (layer.empty())
                            source = host.ViewStore().GetViewSource(id);
                        else if (layer == "Embedded" || layer == "Disk" || layer == "Runtime")
                            source = host.ViewStore().GetViewSource(id, layer == "Embedded" ? ViewLayer_e::Embedded : layer == "Disk" ? ViewLayer_e::Disk : ViewLayer_e::Runtime);
                        else
                            return {false, "Invalid layer"};
                        if (!source)
                            return {false, "View layer not found"};
                        if (source->Text.empty())
                            return {false, "View source unavailable"};
                        result = {{"layer", LayerName(source->Layer)}, {"revision", source->Revision}};
                        if (!args.contains("pointer") && !args.contains("name") && !args.contains("depth"))
                            result["source"] = source->Text;
                        else
                        {
                            // A part of the document: the node at "pointer", or the control named "name", with its pointer; "depth" keeps that many levels of
                            // controls below it and replaces the deeper ones by stubs {Type, Name, $pointer}.
                            const Json document = Json::parse(source->Text);
                            std::string error;
                            const auto pointer = ResolveViewNode(document, args, error);
                            if (!error.empty())
                                return {false, error};
                            const Json &node  = document.at(Json::json_pointer(pointer));
                            result["pointer"] = pointer;
                            if (!args.contains("depth"))
                                result["node"] = node;
                            else if (!args["depth"].is_number_unsigned())
                                return {false, "Invalid depth"};
                            else if (node.is_object() || node.is_array())
                                result["node"] = OutlineMembers(node, pointer, args["depth"].get<size_t>());
                            else
                                result["node"] = node;
                        }
                    }
                    else if (toolName == "ui_view_tree")
                    {
                        auto tree = host.DumpViewTree(stringArg("id", true));
                        if (!tree)
                            return {false, "View not found"};
                        Json items = Json::array();
                        FlattenTree(*tree, items, 0);
                        result = Page(items, offset, limit);
                    }
                    else if (toolName == "ui_list_controls")
                    {
                        Json items = Json::array();
                        for (const auto &n : host.Controls().Names())
                            items.push_back(Json::parse(host.Controls().Find(n)->Describe()));
                        result = Page(items, offset, limit);
                    }
                    else if (toolName == "ui_list_viewmodels")
                    {
                        Json items = Json::array();
                        for (const auto &n : host.ViewModels().Names())
                            items.push_back({{"name", n}, {"members", DescribeMembers(host.ViewModels().Find(n)->Members())}});
                        result = Page(items, offset, limit);
                    }
                    else if (toolName == "ui_read_viewmodel")
                    {
                        auto model = host.ViewModels().Find(stringArg("name", true));
                        if (!model)
                            return {false, "ViewModel not found"};
                        auto parsed = Path_t::Parse(stringArg("path", false));
                        if (!parsed.Ok)
                            return {false, "Invalid path"};
                        auto value = parsed.Path.Resolve(Value_t::FromViewModel(model.get()));
                        if (!value.Ok())
                            return {false, "Path unavailable"};
                        size_t budget = options.MaxPageSize * 4;
                        result        = {{"value", ReadValue(value.Value, offset, limit, 0, budget)}};
                    }
                    else
                    {
                        Json items = Json::array();
                        for (const auto &entry : host.Diagnostics().Entries())
                            items.push_back(PublicDiagnostic(entry));
                        result = Page(items, offset, limit);
                    }
                    auto output = result.dump(-1, ' ', false, Json::error_handler_t::replace);
                    if (output.size() > options.MaxResponseBytes)
                        return {
                            false,
                            toolName == "ui_get_view" ? "Response exceeds size limit; read a part with pointer, name or depth" : "Response exceeds size limit; reduce limit"};
                    return {true, std::move(output)};
                }
                catch (const std::invalid_argument &e)
                {
                    return {false, e.what()};
                }
                catch (...)
                {
                    return {false, "Invalid arguments or tool execution failed"};
                }
            };
            Json schema = {
                {"type", "object"},
                {"properties", {{"offset", {{"type", "integer"}, {"minimum", 0}}}, {"limit", {{"type", "integer"}, {"minimum", 1}, {"maximum", options.MaxPageSize}}}}}};
            schema["additionalProperties"] = false;
            if (toolName == "ui_get_view" || toolName == "ui_view_tree" || toolName == "ui_set_view" || toolName == "ui_patch_view" || toolName == "ui_remove_view" ||
                toolName == "ui_save_view")
            {
                schema["properties"]["id"] = {{"type", "string"}};
                schema["required"]         = Json::array({"id"});
            }
            if (toolName == "ui_set_view")
            {
                schema["properties"]["document"] = {{"type", "object"}};
                schema["required"].push_back("document");
            }
            if (toolName == "ui_patch_view")
            {
                schema["properties"]["patch"] = {{"type", "array"}};
                schema["required"].push_back("patch");
            }
            if (toolName == "ui_set_overlay_open")
            {
                schema["properties"]["open"] = {{"type", "boolean"}};
                schema["required"]           = Json::array({"open"});
            }
            if (toolName == "ui_get_paths")
                schema["properties"]["id"] = {{"type", "string"}};
            if (toolName == "ui_set_styles")
            {
                schema["properties"]["sheet"] = {{"type", "object"}};
                schema["required"]            = Json::array({"sheet"});
            }
            if (toolName == "ui_patch_styles")
            {
                schema["properties"]["patch"] = {{"type", "array"}, {"description", "RFC 6902 operations on the sheet; paths are /<selector>/<declaration>"}};
                schema["required"]            = Json::array({"patch"});
            }
            if (toolName == "ui_get_styles")
                schema["properties"]["selector"] = {{"type", "string"}, {"description", "Only the rule with this selector, as written in the sheet"}};
            if (toolName == "ui_get_view")
            {
                schema["properties"]["layer"] = {{"enum", Json::array({"Embedded", "Disk", "Runtime"})}};
                schema["properties"]["depth"] = {
                    {"type", "integer"},
                    {"minimum", 0},
                    {"description", "Levels of controls kept below the node; deeper ones become {Type, Name, $pointer} stubs"}};
            }
            if (toolName == "ui_get_view" || toolName == "ui_patch_view")
            {
                const char *scope               = toolName == "ui_get_view" ? "Only this node" : "Patch paths are relative to this node";
                schema["properties"]["pointer"] = {{"type", "string"}, {"description", std::string(scope) + ": a JSON pointer into the document"}};
                schema["properties"]["name"]    = {{"type", "string"}, {"description", std::string(scope) + ": the control with this Name"}};
            }
            if (toolName == "ui_set_view" || toolName == "ui_patch_view")
                schema["properties"]["revision"] = {
                    {"type", "integer"},
                    {"minimum", 0},
                    {"description", "Refuse the change unless the displayed document is still this revision (from ui_get_view)"}};
            if (toolName == "ui_read_viewmodel")
            {
                schema["properties"]["name"] = {{"type", "string"}};
                schema["properties"]["path"] = {{"type", "string"}};
                schema["required"]           = Json::array({"name"});
            }
            const char *description = toolName == "ui_list_views"         ? "List views and layers"
                                      : toolName == "ui_get_view"         ? "Read a view source, whole or one node (pointer, name), optionally outlined (depth)"
                                      : toolName == "ui_view_tree"        ? "Inspect the control tree"
                                      : toolName == "ui_list_controls"    ? "List control types"
                                      : toolName == "ui_list_viewmodels"  ? "List ViewModel members"
                                      : toolName == "ui_read_viewmodel"   ? "Read ViewModel values"
                                      : toolName == "ui_set_view"         ? "Create or replace a Runtime view atomically"
                                      : toolName == "ui_patch_view"       ? "Apply JSON Patch to the displayed source as a Runtime view, optionally relative to one node"
                                      : toolName == "ui_remove_view"      ? "Remove the Runtime layer and restore the lower layer"
                                      : toolName == "ui_set_overlay_open" ? "Request overlay visibility"
                                      : toolName == "ui_save_view"        ? "Save Runtime asynchronously; call again with the same id for completion"
                                      : toolName == "ui_get_styles"       ? "Read the global style sheet (null when there is none), or one rule (selector)"
                                      : toolName == "ui_get_paths" ? "Where the view files (<Id>.json) and the theme (Styles.json) are loaded from and saved to, and whether the "
                                                                     "folder is loaded, hot reloaded and writable by the save tools"
                                      : toolName == "ui_list_style_properties" ? "List the style declarations (name, type, limits) and the registered font names"
                                      : toolName == "ui_set_styles"            ? "Replace the global style sheet atomically; a refused sheet keeps the current one"
                                      : toolName == "ui_patch_styles"          ? "Apply JSON Patch to the global style sheet atomically; a refused result keeps the current one"
                                      : toolName == "ui_clear_styles"          ? "Remove the global style sheet"
                                      : toolName == "ui_save_styles"           ? "Save the global style sheet to Styles.json asynchronously; call again for completion"
                                                                               : "List diagnostics";
            if (!registry.Add(toolName, description, schema.dump(), std::move(call)))
                return false;
        }
        return true;
    }
    catch (...)
    {
        return false;
    }
}
} // namespace OverlayUi
