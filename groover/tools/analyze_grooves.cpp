// analyze_grooves: parse Ableton .agr groove files and report swing fits.
//
// Usage: analyze_grooves <file-or-folder> [<file-or-folder> ...]
//
// File arguments are analyzed as given. Folder arguments are searched
// recursively for "*.agr" files (case-sensitive suffix). All collected
// paths are sorted by path string, and one tab-separated line is printed
// per file. With no arguments a one-line usage message is printed and the
// program exits 0. This tool writes no files.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <string>
#include <vector>

#include "groover/agr.hpp"
#include "groover/analysis.hpp"

namespace {

namespace fs = std::filesystem;

std::string readBinaryFile(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        // Unreadable files are treated as empty input (Empty status).
        return std::string();
    }
    return std::string(std::istreambuf_iterator<char>(in),
                       std::istreambuf_iterator<char>());
}

void collectFiles(const fs::path& arg, std::vector<fs::path>& out) {
    std::error_code ec;
    if (!fs::is_directory(arg, ec)) {
        // A file argument, including a nonexistent/unreadable one: reading
        // it yields empty input, so it reports the Empty status.
        out.push_back(arg);
        return;
    }
    fs::recursive_directory_iterator it(arg, fs::directory_options::skip_permission_denied,
                                        ec);
    const fs::recursive_directory_iterator end;
    while (!ec && it != end) {
        std::error_code entryEc;
        if (it->is_regular_file(entryEc) && !entryEc &&
            it->path().extension() == ".agr") {
            out.push_back(it->path());
        }
        it.increment(ec);
    }
}

void printFile(const fs::path& path) {
    groover::Groove groove;
    const groover::AgrError status = groover::parseAgr(readBinaryFile(path), groove);

    // fitSwing already yields the default (non-swing) result for an
    // unknown grid; gate on gridBeats to make that explicit.
    groover::SwingFit fit;
    if (groover::gridBeats(groove.grid) != 0.0) {
        fit = groover::fitSwing(groove);
    }

    std::cout << path.filename().string() << '\t' << groover::agrErrorName(status)
              << '\t' << groove.name << '\t' << groove.grid << '\t'
              << std::fixed << std::setprecision(6)
              << (groove.loopEnd - groove.loopStart) << '\t'
              << groove.notes.size() << '\t'
              << std::fixed << std::setprecision(6) << groove.quantize << '\t'
              << groove.timing << '\t' << groove.random << '\t' << groove.velocity
              << '\t' << (fit.isSwing ? 1 : 0) << '\t'
              << std::fixed << std::setprecision(4) << fit.share << '\t'
              << std::fixed << std::setprecision(6) << fit.maxError << '\n';
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cout << "Usage: analyze_grooves <file-or-folder> [<file-or-folder> ...]\n";
        return 0;
    }

    std::vector<fs::path> files;
    for (int i = 1; i < argc; ++i) {
        collectFiles(fs::path(argv[i]), files);
    }
    std::sort(files.begin(), files.end(),
              [](const fs::path& a, const fs::path& b) {
                  return a.string() < b.string();
              });

    for (const fs::path& file : files) {
        printFile(file);
    }
    return 0;
}
