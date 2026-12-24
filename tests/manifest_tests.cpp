#include "setup/manifest.hpp"
#include <cstdio>
#include <string>

#define CHECK(x) do { if (!(x)) { std::printf("fallo linea %d\n", __LINE__); return 1; } } while (0)

int main() {
    using namespace setup;
    const std::string hash(64, 'a');
    const std::string good = "[product]\nid = demo\nname = Demo\nversion = 1.0\npublisher = Yo\n"
                             "[file]\nsource = a.exe\ndest = bin\\a.exe\nsha256 = " + hash + "\n";
    Manifest m;
    std::string error;
    CHECK(parse(good, m, error));
    CHECK(!parse(good + "[file]\nsource = a\ndest = ..\\x\nsha256 = " + hash, m, error));
    CHECK(!parse(good + "[file]\nsource = a\ndest = C:\\x\nsha256 = " + hash, m, error));
    CHECK(!parse(good + "[file]\nsource = a\ndest = BIN/A.EXE\nsha256 = " + hash, m, error));
    CHECK(!parse(good + "[shortcut]\nname = x\ntarget = otro.exe\n", m, error));
    CHECK(!parse(good + "[script]\n", m, error));
    CHECK(compare_versions("1.2", "1.10") < 0);
    CHECK(compare_versions("1.0", "1.0.0") == 0);
    CHECK(!safe_relative_path("\\x") && !safe_relative_path("a\\\\b") && !safe_relative_path("a."));
    return 0;
}
