#include "pl0/source.hpp"
#include "pl0/pcode.hpp"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {

int run(const std::filesystem::path& path, std::string_view option, bool executeSource) {
    constexpr std::string_view prefix = "--what=";
    if (!executeSource && !option.starts_with(prefix)) return 2;
    auto selections = executeSource ? std::string_view{} : option.substr(prefix.size());
    bool xref = false, quad = false, backpatch = false, pcode = false;
    while (!executeSource) {
        const auto comma = selections.find(',');
        const auto item = selections.substr(0, comma);
        if (item == "xref") xref = true;
        else if (item == "quad") quad = true;
        else if (item == "backpatch") backpatch = true;
        else if (item == "pcode") pcode = true;
        else {
            std::cerr << "Unknown dump selection: " << item << '\n';
            return 2;
        }
        if (comma == std::string_view::npos) break;
        selections.remove_prefix(comma + 1);
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        std::cerr << "Cannot open source: " << path << '\n';
        return 2;
    }
    const std::string bytes{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
    std::string_view source = bytes;
    if (source.starts_with("\xEF\xBB\xBF")) source.remove_prefix(3);
    const auto result = pl0::compileSource(source);
    for (const auto& diagnostic : result.diagnostics) {
        const auto level = diagnostic.severity == pl0::Severity::Error ? "error" :
                           diagnostic.severity == pl0::Severity::Warning ? "warning" : "note";
        std::cerr << diagnostic.source.line << ':' << diagnostic.source.column << ' '
                  << level << ' ' << diagnostic.code << ' ' << diagnostic.subject << '\n';
    }
    if (!result.ok()) return 1;
    if (xref) pl0::dumpXref(std::cout, result);
    if (quad) pl0::dumpQuads(std::cout, result);
    if (backpatch) pl0::dumpBackpatch(std::cout, result);
    if (executeSource || pcode) {
        const auto code = pl0::generatePcode(result);
        if (pcode) pl0::dumpPcode(std::cout, code);
        if (executeSource) {
            const auto error = pl0::execute(code, std::cin, std::cout,
                                            option == "--trace-vm" ? &std::cerr : nullptr);
            if (error) {
                std::cerr << error->source.line << ':' << error->source.column
                          << " runtime error at P-code " << error->pc << ": " << error->message << '\n';
                return 1;
            }
        }
    }
    return 0;
}

}  // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv) {
#else
int main(int argc, char** argv) {
#endif
    if (argc == 4 && std::filesystem::path(argv[1]) == "dump") {
        return run(argv[2], std::filesystem::path(argv[3]).string(), false);
    }
    if ((argc == 3 || argc == 4) && std::filesystem::path(argv[1]) == "run") {
        const auto option = argc == 4 ? std::filesystem::path(argv[3]).string() : std::string{};
        if (option.empty() || option == "--trace-vm") return run(argv[2], option, true);
    }
    std::cerr << "Usage: pl0 run FILE [--trace-vm]\n"
                 "       pl0 dump FILE --what=xref,quad,backpatch,pcode\n";
    return 2;
}
