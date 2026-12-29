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

// overlay_ui_embed_views_tool: the build step behind the CMake function overlay_ui_embed_views (cmake/OverlayUiEmbedViews.cmake).
//
//     overlay_ui_embed_views_tool --output <file.cpp> --function <Identifier> [<name>=<file.json> ...]
//
// Checks that every file is valid JSON, then writes a C++ source that holds the bytes of the files (as byte arrays: no string literal, so no limit of
// the compiler on their length) and defines OverlayUi::GetEmbeddedViews_<Identifier>() (EmbeddedViews.h). Nothing is written when a file is refused:
// every error is printed, one per line, in the format of the compiler (so that an IDE makes it a clickable error), and the exit code is 1.
//
// The check is the one of the library: the same parser (nlohmann-json), strict (nothing after the value, no comment, no trailing comma, valid UTF-8)
// and, like ParseJsonDocument, a key repeated in an object is an error. Why not string(JSON) of CMake: it accepts comments, a trailing comma and
// garbage after the value, which the library refuses when it loads the view. What the tool does not check is what only the host knows: the controls,
// the properties, the limits of LoadLimits_t. Those are reported by UiHost_t::AddView when the view is loaded.
//
// Standalone on purpose (it includes nothing of the library and only needs nlohmann-json): it is built at build time and has to run on the machine
// that builds, so it must not drag the renderer or ImGui in.

#include <nlohmann/json.hpp>

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace
{

struct View_t
{
    std::string Name;
    std::string Path;
    std::string Bytes;
};

// "<path>(<line>,<column>): error: <message>" for Visual Studio, "<path>:<line>:<column>: error: <message>" elsewhere. Line and column are 0 when
// unknown (a repeated key, a file that cannot be read).
void ReportError(const std::string &path, size_t line, size_t column, const std::string &message)
{
    std::string text = path;
#ifdef _MSC_VER
    if (line != 0)
        text += "(" + std::to_string(line) + "," + std::to_string(column) + ")";
    text += ": error: ";
#else
    if (line != 0)
        text += ":" + std::to_string(line) + ":" + std::to_string(column);
    text += ": error: ";
#endif
    text += message;
    std::fprintf(stderr, "%s\n", text.c_str());
}

// Line and column (1-based, in bytes) of the byte at `offset`.
std::pair<size_t, size_t> LineColumn(const std::string &text, size_t offset)
{
    size_t line   = 1;
    size_t column = 1;
    for (size_t i = 0; i < offset && i < text.size(); ++i)
    {
        if (text[i] == '\n')
        {
            ++line;
            column = 1;
        }
        else
        {
            ++column;
        }
    }
    return {line, column};
}

// nlohmann-json says "[json.exception.parse_error.101] parse error at line 1, column 7: syntax error ...": the location is reported separately, so only
// the reason is kept.
std::string ReasonOf(std::string what)
{
    const size_t bracket = what.find("] ");
    if (what.rfind("[json.exception.", 0) == 0 && bracket != std::string::npos)
        what.erase(0, bracket + 2);
    if (what.rfind("parse error at ", 0) == 0)
    {
        const size_t colon = what.find(": ");
        if (colon != std::string::npos)
            what.erase(0, colon + 2);
    }
    return what;
}

std::string EscapePointer(const std::string &key)
{
    std::string result;
    for (char c : key)
    {
        if (c == '~')
            result += "~0";
        else if (c == '/')
            result += "~1";
        else
            result.push_back(c);
    }
    return result;
}

// The SAX handler of the strict parse. It builds nothing: it only tracks the keys of every object, to refuse a repeated one, and where it is, to say so.
class Checker_t
{
  public:
    using Json_type = nlohmann::json;

    bool null() { return _EndValue(); }
    bool boolean(bool) { return _EndValue(); }
    bool number_integer(Json_type::number_integer_t) { return _EndValue(); }
    bool number_unsigned(Json_type::number_unsigned_t) { return _EndValue(); }
    bool number_float(Json_type::number_float_t, const Json_type::string_t &) { return _EndValue(); }
    bool string(Json_type::string_t &) { return _EndValue(); }
    bool binary(Json_type::binary_t &) { return _EndValue(); }

    bool start_object(size_t)
    {
        _Stack.push_back({true});
        return true;
    }
    bool start_array(size_t)
    {
        _Stack.push_back({false});
        return true;
    }
    bool end_object()
    {
        _Stack.pop_back();
        return _EndValue();
    }
    bool end_array()
    {
        _Stack.pop_back();
        return _EndValue();
    }

    bool key(Json_type::string_t &key)
    {
        Frame_t &frame = _Stack.back();
        frame.Key      = key;
        if (!frame.Keys.insert(key).second)
        {
            _Repeated = "the key \"" + key + "\" is repeated (at " + _Pointer() + ")";
            return false;
        }
        return true;
    }

    // Called by nlohmann-json when the syntax is wrong; `position` is the number of bytes read when it was found.
    bool parse_error(size_t position, const std::string &, const nlohmann::detail::exception &exception)
    {
        _Position = position;
        _Reason   = ReasonOf(exception.what());
        return false;
    }

    // Set when the parse was stopped by a repeated key (which is not a syntax error for the parser).
    const std::string &Repeated() const { return _Repeated; }
    size_t Position() const { return _Position; }
    const std::string &Reason() const { return _Reason; }

  private:
    struct Frame_t
    {
        bool IsObject = false;
        std::string Key;  // Object: the key of the member being read.
        size_t Index = 0; // Array: the index of the item being read.
        std::set<std::string> Keys;
    };

    // A value is complete: the next item of the array that holds it.
    bool _EndValue()
    {
        if (!_Stack.empty() && !_Stack.back().IsObject)
            ++_Stack.back().Index;
        return true;
    }

    std::string _Pointer() const
    {
        std::string pointer;
        for (const Frame_t &frame : _Stack)
            pointer += "/" + (frame.IsObject ? EscapePointer(frame.Key) : std::to_string(frame.Index));
        return pointer.empty() ? "document" : pointer;
    }

    std::vector<Frame_t> _Stack;
    std::string _Repeated;
    std::string _Reason;
    size_t _Position = 0;
};

// True when the file is valid; otherwise prints the error.
bool CheckJson(const View_t &view)
{
    if (view.Bytes.empty())
    {
        ReportError(view.Path, 0, 0, "invalid JSON: the file is empty");
        return false;
    }

    Checker_t checker;
    bool ok = false;
    try
    {
        // strict: nothing after the value; ignore_comments false: a comment is an error. Same flags as ParseJsonDocument.
        ok = nlohmann::json::sax_parse(view.Bytes.begin(), view.Bytes.end(), &checker, nlohmann::json::input_format_t::json, true, false);
    }
    catch (const std::exception &e)
    {
        ReportError(view.Path, 0, 0, std::string("invalid JSON: ") + e.what());
        return false;
    }
    if (ok)
        return true;

    if (!checker.Repeated().empty())
    {
        ReportError(view.Path, 0, 0, "invalid JSON: " + checker.Repeated());
        return false;
    }

    // `position` bytes were read: the offending byte is the last one.
    const auto [line, column] = LineColumn(view.Bytes, checker.Position() == 0 ? 0 : checker.Position() - 1);
    ReportError(view.Path, line, column, "invalid JSON: " + (checker.Reason().empty() ? std::string("syntax error") : checker.Reason()));
    return false;
}

bool IsIdentifier(const std::string &text)
{
    if (text.empty() || (text[0] >= '0' && text[0] <= '9'))
        return false;
    for (char c : text)
    {
        const bool valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
        if (!valid)
            return false;
    }
    return true;
}

// The name goes into a C++ string literal and is a view id: letters, digits, '_', '-' and '.'.
bool IsViewName(const std::string &text)
{
    if (text.empty())
        return false;
    for (char c : text)
    {
        const bool valid = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.';
        if (!valid)
            return false;
    }
    return true;
}

bool ReadFile(const std::string &path, std::string &bytes)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        return false;
    bytes.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    return !file.bad();
}

std::string Generate(const std::string &function, const std::vector<View_t> &views)
{
    std::ostringstream out;
    out << "// Generated by overlay_ui_embed_views. Do not edit: the file is regenerated when a view changes.\n"
           "#include <OverlayUi/EmbeddedViews.h>\n"
           "\n";
    if (!views.empty())
        out << "namespace\n"
               "{\n"
               "\n";

    static const char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < views.size(); ++i)
    {
        const std::string &bytes = views[i].Bytes;
        out << "// " << views[i].Name << " (" << bytes.size() << " bytes)\n";
        out << "const unsigned char View" << i << "[] = {";
        for (size_t b = 0; b < bytes.size(); ++b)
        {
            if (b % 16 == 0)
                out << "\n    ";
            else
                out << ' ';
            const unsigned char value = static_cast<unsigned char>(bytes[b]);
            out << "0x" << hex[value >> 4] << hex[value & 15] << ',';
        }
        out << "\n};\n\n";
    }

    if (!views.empty())
    {
        out << "const OverlayUi::EmbeddedViewData_t Table[] = {\n";
        for (size_t i = 0; i < views.size(); ++i)
            out << "    {\"" << views[i].Name << "\", View" << i << ", sizeof(View" << i << ")},\n";
        out << "};\n\n"
               "} // namespace\n"
               "\n";
    }

    out << "namespace OverlayUi\n"
           "{\n"
           "\n"
           "EmbeddedViews_t GetEmbeddedViews_"
        << function
        << "()\n"
           "{\n";
    if (views.empty())
        out << "    return EmbeddedViews_t();\n";
    else
        out << "    return EmbeddedViews_t(Table, sizeof(Table) / sizeof(Table[0]));\n";
    out << "}\n"
           "\n"
           "} // namespace OverlayUi\n";
    return out.str();
}

int Usage()
{
    std::fprintf(stderr, "usage: overlay_ui_embed_views_tool --output <file.cpp> --function <Identifier> [<name>=<file.json> ...]\n");
    return 2;
}

} // namespace

int main(int argc, char **argv)
{
    std::string output;
    std::string function;
    std::vector<View_t> views;

    for (int i = 1; i < argc; ++i)
    {
        const std::string argument = argv[i];
        if (argument == "--output" || argument == "--function")
        {
            if (i + 1 >= argc)
                return Usage();
            (argument == "--output" ? output : function) = argv[++i];
            continue;
        }

        const size_t equal = argument.find('=');
        if (equal == std::string::npos)
            return Usage();
        views.push_back({argument.substr(0, equal), argument.substr(equal + 1), {}});
    }
    if (output.empty() || !IsIdentifier(function))
        return Usage();

    bool ok = true;
    std::set<std::string> names;
    for (View_t &view : views)
    {
        if (!IsViewName(view.Name))
        {
            ReportError(view.Path, 0, 0, "\"" + view.Name + "\" is not a valid view name (letters, digits, '_', '-' and '.')");
            ok = false;
        }
        else if (!names.insert(view.Name).second)
        {
            ReportError(view.Path, 0, 0, "the view name \"" + view.Name + "\" is used by another file");
            ok = false;
        }

        if (!ReadFile(view.Path, view.Bytes))
        {
            ReportError(view.Path, 0, 0, "cannot read the file");
            ok = false;
            continue;
        }
        if (!CheckJson(view))
            ok = false;
    }
    if (!ok)
        return 1;

    const std::string source = Generate(function, views);
    std::ofstream file(output, std::ios::binary | std::ios::trunc);
    file.write(source.data(), static_cast<std::streamsize>(source.size()));
    file.close();
    if (!file)
    {
        ReportError(output, 0, 0, "cannot write the file");
        return 1;
    }
    return 0;
}
