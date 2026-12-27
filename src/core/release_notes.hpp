#pragma once

#include <sstream>
#include <string>

namespace twns {

/// The list of changes for the update window out of a release's text on GitHub (Markdown): the
/// headings («###», the names of groups, end with a colon here) and the points («-») of the part under
/// «## Українська» or «## English». A text without such parts is taken whole.
inline std::string changesFromRelease(const std::string& text, bool english) {
    auto starts = [](const std::string& line, const char* with) { return line.rfind(with, 0) == 0; };
    auto plain = [](std::string line) {
        for (const char* mark : {"**", "`"})
            for (size_t at; (at = line.find(mark)) != std::string::npos;) line.erase(at, std::string(mark).size());
        for (size_t open = 0; (open = line.find('[', open)) != std::string::npos;) {  // [words](address)
            const size_t middle = line.find("](", open), end = middle == std::string::npos ? middle : line.find(')', middle);
            if (end == std::string::npos) break;
            line.erase(middle, end - middle + 1);
            line.erase(open, 1);
        }
        return line;
    };
    const std::string wanted = english ? "## English" : "## Українська";
    const bool parts = text.find(wanted) != std::string::npos;
    bool inside = !parts;
    std::string out;
    std::istringstream lines(text);
    for (std::string line; std::getline(lines, line);) {
        while (!line.empty() && (unsigned char)line.back() <= ' ') line.pop_back();
        if (parts && starts(line, "## ")) inside = line == wanted;
        else if (!inside) continue;
        else if (starts(line, "### ")) out += plain(line.substr(4)) + (line.back() == ':' ? "\n" : ":\n");
        else if (starts(line, "- ") || starts(line, "* ")) out += plain(line.substr(2)) + "\n";
    }
    return out;
}

}  // namespace twns
