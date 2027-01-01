#include "adamz/ui/locale_packs.h"

#include <cstdlib>
#include <iostream>

using namespace adamz::ui;

namespace {

void Check(bool value, const char* message) {
    if (!value) {
        std::cerr << "FAIL: " << message << '\n';
        std::exit(1);
    }
}

}  // namespace

int main() {
    LocalizationCatalog catalog;
    auto reg = RegisterBuiltinLocalePacks(catalog);
    Check(reg.ok(), "all built-in locale packs registered");

    Check(catalog.SetActiveLocale("es").ok() && catalog.Translate("nav.backup") == "Respaldo",
          "spanish pack active");
    Check(catalog.Translate("safety.confirm_critical") == "Confirm critical action: {0}",
          "missing key falls back to english");

    Check(catalog.SetActiveLocale("de").ok() && catalog.Translate("action.confirm") == "Bestaetigen",
          "german pack active");
    Check(catalog.SetActiveLocale("fr").ok() && catalog.Translate("nav.files") == "Fichiers",
          "french pack active");
    Check(catalog.SetActiveLocale("hi-Latn").ok() && catalog.Translate("status.ready") == "Taiyar",
          "hinglish pack active");

    Check(catalog.RegisteredLocales().size() == 5, "en + 4 packs registered");
    std::cout << "All locale packs tests passed\n";
    return 0;
}
