// End-to-end codegen test on a synthetic DOL:
//  - il nome di default deriva dallo stem dell'input (spazi, parentesi, virgole);
//  - --split 1 mantiene il file unico legacy, con marcatore (file principale), e ripulisce
//    parti/header stale;
//  - --split 2 genera l'header condiviso con preambolo e prototipi una sola volta,
//    file principale e parti lo includono senza duplicarli;
//  - il passaggio da split 2 a split 1 rimuove header condiviso e file parte;
//  - i sorgenti generati da input precedenti vengono rimossi tramite il marcatore in prima riga.
#include "recompiler_api.hpp"
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

static int failures = 0;

static void Check(bool cond, const char* what) {
    if (!cond) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

static std::string ReadText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f) return {};
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

static std::string FirstLine(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::string line;
    std::getline(f, line);
    if (!line.empty() && line.back() == '\r') line.pop_back();
    return line;
}

static void WriteText(const fs::path& p, const std::string& s) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << s;
}

static bool Contains(const std::string& text, const std::string& needle) {
    return text.find(needle) != std::string::npos;
}

static size_t Count(const std::string& text, const std::string& needle) {
    size_t n = 0;
    for (size_t pos = text.find(needle); pos != std::string::npos;
         pos = text.find(needle, pos + needle.size())) {
        ++n;
    }
    return n;
}

static int Run(const std::string& dolPath, const std::string& outPath, const std::string& split,
               std::string& captured) {
    std::vector<std::string> args = {"make-wii-great-again", dolPath};
    if (!outPath.empty()) args.push_back(outPath);
    if (!split.empty()) {
        args.push_back("--split");
        args.push_back(split);
    }
    std::vector<char*> argv;
    argv.reserve(args.size() + 1);
    for (auto& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    std::ostringstream out;
    std::streambuf* old = std::cout.rdbuf(out.rdbuf());
    int rc = RunMakeWiiGreatAgainRecompiler((int)args.size(), argv.data());
    std::cout.rdbuf(old);
    captured = out.str();
    return rc;
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: test_codegen_split <test.dol> <out_dir> <large.dol>\n");
        return 2;
    }
    const std::string dolPath = fs::absolute(fs::path(argv[1])).string();
    const fs::path outRoot = fs::absolute(fs::path(argv[2]));
    const std::string largeDolPath = fs::absolute(fs::path(argv[3])).string();

    // --- Stem dell'output: preserva spazi/parentesi/virgole, sanifica il resto ---
    {
        Check(RecompilerOutputStem("Need for Speed - Undercover (Europe) (Es,It).rvz") ==
                  "Need for Speed - Undercover (Europe) (Es,It)",
              "stem keeps spaces, parentheses and commas");
        Check(RecompilerOutputStem("C:\\games\\My Game (USA).wbfs") == "My Game (USA)",
              "stem ignores directories");
        Check(RecompilerOutputStem("/games/My Game (USA, EU).iso") == "My Game (USA, EU)",
              "stem handles forward slashes");
        Check(RecompilerOutputStem("game.v2.dol") == "game.v2", "stem strips only last extension");
        Check(RecompilerOutputStem("a<b>c:d\"e|f?g*h.dol") == "a_b_c_d_e_f_g_h",
              "stem replaces invalid filename characters");
        Check(RecompilerOutputStem(std::string("a\tb") + char(1) + ".dol") == "a_b_",
              "stem replaces control characters");
        Check(RecompilerOutputStem("game. . .dol") == "game", "stem trims trailing dots/spaces");
        Check(RecompilerOutputStem("game;v2.dol") == "game_v2", "stem replaces CMake list separator");
        Check(RecompilerOutputStem("") == "game", "empty stem falls back to game");
        Check(RecompilerOutputStem("...dol") == "game", "dots-only stem falls back to game");
        Check(RecompilerOutputStem("C:\\") == "game", "drive root falls back to game");
        Check(RecompilerOutputStem("\\\\.\\PhysicalDrive2") == "game",
              "raw device falls back to game");
        Check(RecompilerOutputStem("/dev/sr0") == "game", "device node falls back to game");
    }

    // --- --split 1: file unico legacy + pulizia file stale ---
    {
        const fs::path dir = outRoot / "single";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        WriteText(dir / "recompiled_game_shared.hpp", "// stale header\n");
        WriteText(dir / "recompiled_game_3.cpp", "// stale part\n");

        std::string log;
        const fs::path mainPath = dir / "recompiled_game.cpp";
        int rc = Run(dolPath, mainPath.string(), "1", log);
        Check(rc == 0, "split 1 exit code");
        Check(!fs::exists(dir / "recompiled_game_shared.hpp"), "split 1 removes stale shared header");
        Check(!fs::exists(dir / "recompiled_game_3.cpp"), "split 1 removes stale part");
        Check(FirstLine(mainPath).find("(file principale)") != std::string::npos,
              "split 1 marks main file");

        const std::string main = ReadText(mainPath);
        Check(Contains(main, "#include <windows.h>"), "split 1 keeps inline preamble");
        Check(Contains(main, "#include \"wii_runtime.hpp\""), "split 1 keeps runtime includes");
        Check(Contains(main, "using namespace WiiPort;"), "split 1 keeps using namespace");
        Check(Contains(main, "namespace WiiPort { PPCContext g_GameContext; }"),
              "split 1 defines g_GameContext");
        Check(!Contains(main, "_shared.hpp"), "split 1 does not include shared header");
        Check(Count(main, "void Func_0x80004000(PPCContext* ctx);") == 1,
              "split 1 has prototype once");
        Check(Contains(main, "[HOOKS] Funzioni libogc agganciate:"), "runtime hook summary present");
        Check(Contains(main, "(hook emessi: "), "runtime hook summary reports emitted count");
        Check(Contains(main, "(saltati:"), "runtime hook summary reports skipped hooks");
        Check(Contains(main, "static WII_NOINLINE void RunRecompiledBootstrapInitial()"),
              "bootstrap heavy path lives outside setjmp frame");
        Check(Contains(main, "static WII_NOINLINE void RunRecompiledBootstrap()"),
              "bootstrap setjmp wrapper emitted");
        const size_t startFn = main.find("int StartRecompiledGame()");
        Check(startFn != std::string::npos, "StartRecompiledGame emitted");
        if (startFn != std::string::npos) {
            const size_t startEnd = main.find("\n}\n", startFn);
            const std::string startBody =
                main.substr(startFn, startEnd == std::string::npos ? std::string::npos : startEnd - startFn);
            Check(!Contains(startBody, "setjmp("), "StartRecompiledGame has no setjmp frame");
            Check(Contains(startBody, "RunRecompiledBootstrap();"),
                  "StartRecompiledGame calls bootstrap wrapper");
        }

        Check(Contains(log, "[LIFTER] Diagnostica: "), "stdout lifter diagnostics");
        Check(Contains(log, "[HOOKS] Hook emessi: "), "stdout hook diagnostics");
        Check(Contains(log, "[HOOKS]   saltato: "), "stdout skipped hook details");
    }

    // --- --split 2: header condiviso, nessuna duplicazione in main/parti ---
    std::string partText;
    std::string headerText;
    {
        const fs::path dir = outRoot / "split";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);

        std::string log;
        const fs::path mainPath = dir / "recompiled_game.cpp";
        int rc = Run(dolPath, mainPath.string(), "2", log);
        Check(rc == 0, "split 2 exit code");

        const fs::path headerPath = dir / "recompiled_game_shared.hpp";
        const fs::path partPath = dir / "recompiled_game_1.cpp";
        Check(fs::exists(headerPath), "split 2 creates shared header");
        Check(fs::exists(partPath), "split 2 creates part file");
        if (!fs::exists(headerPath) || !fs::exists(partPath)) return 1;

        headerText = ReadText(headerPath);
        partText = ReadText(partPath);
        const std::string main = ReadText(mainPath);

        Check(Contains(headerText, "#pragma once"), "shared header has pragma once");
        Check(Contains(headerText, "#include <windows.h>"), "shared header has preamble");
        Check(Contains(headerText, "using namespace WiiPort;"), "shared header has using namespace");
        Check(Contains(headerText, "extern PPCContext g_GameContext;"),
              "shared header declares g_GameContext extern");
        Check(Count(headerText, "(PPCContext* ctx);") == 2, "shared header lists all prototypes once");
        Check(FirstLine(mainPath).find("(file principale)") != std::string::npos,
              "split 2 main has main marker");
        Check(FirstLine(headerPath).find("(header condiviso)") != std::string::npos,
              "split 2 header has shared marker");
        Check(FirstLine(partPath).find("(file parte)") != std::string::npos,
              "split 2 part has part marker");

        Check(Contains(main, "#include \"recompiled_game_shared.hpp\""), "main includes shared header");
        Check(!Contains(main, "#include <windows.h>"), "main has no duplicated preamble");
        Check(!Contains(main, "void Func_0x80004000(PPCContext* ctx);"),
              "main has no duplicated prototype");
        Check(Contains(main, "namespace WiiPort { PPCContext g_GameContext; }"),
              "main defines g_GameContext");
        Check(Contains(main, "void Func_0x"), "main still holds chunk 0 body");

        Check(Contains(partText, "#include \"recompiled_game_shared.hpp\""), "part includes shared header");
        Check(!Contains(partText, "#include <windows.h>"), "part has no duplicated preamble");
        Check(!Contains(partText, "using namespace WiiPort;"), "part does not repeat using namespace");
        Check(!Contains(partText, "(PPCContext* ctx);"), "part has no prototypes");
        Check(Contains(partText, "void Func_0x"), "part has generated function body");

        // I prototipi dei due corpi compaiono solo nell'header condiviso.
        const std::string all = main + partText;
        Check(Count(all, "void Func_0x80004000(PPCContext* ctx);") == 0,
              "no prototype duplicates outside shared header");
        Check(Count(all, "void Func_0x80004030(PPCContext* ctx);") == 0,
              "no prototype duplicates for helper outside shared header");
        Check(Contains(headerText, "void Func_0x80004000(PPCContext* ctx);"),
              "shared header declares entry function");
        Check(Contains(headerText, "void Func_0x80004030(PPCContext* ctx);"),
              "shared header declares helper function");
    }

    // --- Ritorno a --split 1 nello stesso output: rimuove header e parti ---
    {
        const fs::path dir = outRoot / "split";
        const fs::path mainPath = dir / "recompiled_game.cpp";
        std::string log;
        int rc = Run(dolPath, mainPath.string(), "1", log);
        Check(rc == 0, "split 2 -> split 1 exit code");
        Check(!fs::exists(dir / "recompiled_game_shared.hpp"), "switch to split 1 removes shared header");
        Check(!fs::exists(dir / "recompiled_game_1.cpp"), "switch to split 1 removes part file");
        const std::string main = ReadText(mainPath);
        Check(Contains(main, "#include <windows.h>"), "switch to split 1 restores inline preamble");
        Check(Count(main, "(PPCContext* ctx);") == 2, "switch to split 1 restores inline prototypes");
        Check(FirstLine(mainPath).find("(file principale)") != std::string::npos,
              "switch to split 1 keeps main marker");
    }

    // --- Nome derivato dallo stem, marcatori e pulizia cross-stem ---
    {
        const fs::path dir = outRoot / "derived_name";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        const std::string legacyMarker =
            "// Codice generato automaticamente da Make Wii Great Again AOT Recompiler";
        WriteText(dir / "recompiled_game.cpp", legacyMarker + "\n// legacy main\n");
        WriteText(dir / "recompiled_game_1.cpp", legacyMarker + " (file parte)\n// legacy part\n");
        WriteText(dir / "recompiled_game_shared.hpp", legacyMarker + " (header condiviso)\n");
        WriteText(dir / "Other Game (USA).cpp", legacyMarker + " (file principale)\n// other stem\n");
        WriteText(dir / "Other Game (USA)_2.cpp", legacyMarker + " (file parte)\n");
        WriteText(dir / "Other Game (USA)_shared.hpp", legacyMarker + " (header condiviso)\n");
        WriteText(dir / "user_source.cpp", "// user file, not generated\n");

        const std::string stem = "Need for Speed - Undercover (Europe) (Es,It)";
        const fs::path mainPath = dir / (stem + ".cpp");
        std::string log;
        int rc = Run(dolPath, mainPath.string(), "2", log);
        Check(rc == 0, "derived name split exit code");
        Check(fs::exists(mainPath), "derived main file name");
        Check(fs::exists(dir / (stem + "_shared.hpp")), "derived shared header name");
        Check(fs::exists(dir / (stem + "_1.cpp")), "derived part file name");
        Check(!fs::exists(dir / "recompiled_game.cpp"), "cleanup removes legacy generated main");
        Check(!fs::exists(dir / "recompiled_game_1.cpp"), "cleanup removes legacy generated part");
        Check(!fs::exists(dir / "recompiled_game_shared.hpp"), "cleanup removes legacy shared header");
        Check(!fs::exists(dir / "Other Game (USA).cpp"), "cleanup removes main of another stem");
        Check(!fs::exists(dir / "Other Game (USA)_2.cpp"), "cleanup removes part of another stem");
        Check(!fs::exists(dir / "Other Game (USA)_shared.hpp"),
              "cleanup removes shared header of another stem");
        Check(fs::exists(dir / "user_source.cpp"), "cleanup keeps non-generated cpp");
        if (fs::exists(mainPath) && fs::exists(dir / (stem + "_shared.hpp")) &&
            fs::exists(dir / (stem + "_1.cpp"))) {
            const std::string main = ReadText(mainPath);
            const std::string headerText2 = ReadText(dir / (stem + "_shared.hpp"));
            const std::string partText2 = ReadText(dir / (stem + "_1.cpp"));
            Check(FirstLine(mainPath).find("(file principale)") != std::string::npos,
                  "derived main has main marker");
            Check(FirstLine(dir / (stem + "_shared.hpp")).find("(header condiviso)") != std::string::npos,
                  "derived shared header has marker");
            Check(FirstLine(dir / (stem + "_1.cpp")).find("(file parte)") != std::string::npos,
                  "derived part has marker");
            Check(Contains(main, "#include \"" + stem + "_shared.hpp\""),
                  "derived main includes derived shared header");
            Check(Contains(partText2, "#include \"" + stem + "_shared.hpp\""),
                  "derived part includes derived shared header");
            Check(Contains(headerText2, "void Func_0x80004000(PPCContext* ctx);"),
                  "derived shared header has prototypes");
        }

        rc = Run(dolPath, mainPath.string(), "1", log);
        Check(rc == 0, "derived name split 1 rerun exit code");
        Check(!fs::exists(dir / (stem + "_shared.hpp")), "rerun split 1 removes derived shared header");
        Check(!fs::exists(dir / (stem + "_1.cpp")), "rerun split 1 removes derived part");
        Check(fs::exists(mainPath), "rerun split 1 keeps derived main");
        Check(FirstLine(mainPath).find("(file principale)") != std::string::npos,
              "derived single-file main has main marker");
        Check(fs::exists(dir / "user_source.cpp"), "rerun keeps non-generated cpp");
    }

    // --- Input piccolo: default (auto) resta file unico ---
    {
        const fs::path dir = outRoot / "auto_small";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        const fs::path mainPath = dir / "recompiled_game.cpp";
        std::string log;
        int rc = Run(dolPath, mainPath.string(), "", log);
        Check(rc == 0, "default auto small exit code");
        Check(!fs::exists(dir / "recompiled_game_shared.hpp"), "default auto small stays single file");
        Check(fs::exists(mainPath), "default auto small writes main file");
    }

    // --- Output di default senza argomento: nome derivato dallo stem dell'input ---
    {
        const fs::path dir = outRoot / "default_name";
        const fs::path cwd = dir / "run";
        const fs::path inputDir = dir / "input";
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(cwd);
        fs::create_directories(inputDir);
        const fs::path namedDol = inputDir / "Need for Speed - Undercover (Europe) (Es,It).dol";
        fs::copy_file(dolPath, namedDol, fs::copy_options::overwrite_existing);
        const fs::path prev = fs::current_path();
        fs::current_path(cwd);
        std::string log;
        const int rc = Run(namedDol.string(), "", "", log);
        fs::current_path(prev);
        Check(rc == 0, "default output exit code");
        const fs::path expected = cwd / "Need for Speed - Undercover (Europe) (Es,It).cpp";
        Check(fs::exists(expected), "default output derives name from input stem");
        Check(Contains(log, "Need for Speed - Undercover (Europe) (Es,It).cpp"),
              "default output logged with derived name");
        if (fs::exists(expected)) {
            Check(FirstLine(expected).find("(file principale)") != std::string::npos,
                  "default output has main marker");
        }
    }

    // --- DOL grande: auto (default) e --split 1 alzano comunque il numero di TU ---
    for (const auto& [name, split] : std::vector<std::pair<const char*, std::string>>{
             {"auto_large", ""}, {"floor_large", "1"}}) {
        const fs::path dir = outRoot / name;
        std::error_code ec;
        fs::remove_all(dir, ec);
        fs::create_directories(dir);
        const fs::path mainPath = dir / "recompiled_game.cpp";
        std::string log;
        int rc = Run(largeDolPath, mainPath.string(), split, log);
        Check(rc == 0, "large DOL split exit code");
        Check(fs::exists(dir / "recompiled_game_shared.hpp"), "large DOL creates shared header");
        Check(fs::exists(dir / "recompiled_game_1.cpp"), "large DOL creates at least one part");
        Check(Contains(log, "[SPLIT] Suddivisione in "), "large DOL logs effective split");
        if (split == "1")
            Check(Contains(log, "[SPLIT] Limite dimensione TU: split 1 ->"),
                  "large DOL raises even explicit split 1");
    }

    if (failures != 0) {
        std::fprintf(stderr, "%d codegen split check(s) failed\n", failures);
        return 1;
    }
    std::printf("ALL CODEGEN SPLIT TESTS PASSED\n");
    return 0;
}
