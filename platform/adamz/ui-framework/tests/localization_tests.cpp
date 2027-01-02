#include "adamz/ui/localization.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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
    Check(IsValidLocaleTag("en"), "en valid");
    Check(IsValidLocaleTag("en-US"), "en-US valid");
    Check(IsValidLocaleTag("zh-Hans"), "zh-Hans valid");
    Check(!IsValidLocaleTag(""), "empty invalid");
    Check(!IsValidLocaleTag("e"), "single char invalid");
    Check(!IsValidLocaleTag("en-123"), "numeric subtag invalid");
    Check(!IsValidLocaleTag("../en"), "traversal tag invalid");

    LocalizationCatalog catalog;
    Check(catalog.ActiveLocale() == "en", "default locale is en");
    Check(catalog.Translate("app.title") == "Adamz Recovery", "builtin english title");
    Check(catalog.Translate("missing.key") == "missing.key", "missing key returns key");

    // Register base Hindi and regional Hindi override.
    Check(catalog.RegisterLocale("hi", {{"nav.home", "Hom"}, {"nav.backup", "Bakap"}}).ok(),
          "register hi");
    Check(catalog.RegisterLocale("hi-in", {{"nav.home", "Mukhya"}}).ok(),
          "register hi-IN normalized");
    Check(catalog.SetActiveLocale("hi-IN").ok(), "set hi-IN active");
    Check(catalog.ActiveLocale() == "hi-IN", "active locale normalized");
    Check(catalog.Translate("nav.home") == "Mukhya", "exact locale match");
    Check(catalog.Translate("nav.backup") == "Bakap", "base language fallback");
    Check(catalog.Translate("nav.reboot") == "Reboot", "default english fallback");

    // Base language activation when region variant is not registered.
    Check(catalog.SetActiveLocale("en-GB").ok(), "en-GB falls back to registered en");
    Check(catalog.Translate("nav.home") == "Home", "en-GB resolves via en");

    // Unregistered locale rejected.
    Check(!catalog.SetActiveLocale("fr-FR").ok(), "unregistered locale rejected");

    // Validation rejections.
    Check(!catalog.RegisterLocale("es", {}).ok(), "empty table rejected");
    Check(!catalog.RegisterLocale("es", {{"bad key", "Hola"}}).ok(), "unsafe key rejected");
    Check(!catalog.RegisterLocale("es", {{"nav.home", "Ho\nla"}}).ok(),
          "control char in value rejected");

    std::string invalid_utf8 = "bad";
    invalid_utf8.push_back(static_cast<char>(0xc0));
    invalid_utf8.push_back(static_cast<char>(0xaf));
    Check(!catalog.RegisterLocale("es", {{"nav.home", invalid_utf8}}).ok(),
          "overlong invalid UTF-8 sequence rejected");

    // Single-pass placeholder formatting (does not recursively expand {1} inside arg0).
    Check(catalog.SetActiveLocale("en").ok(), "switch back to en");
    Check(catalog.Format("storage.capacity", {"10 GB", "64 GB"}) == "10 GB free of 64 GB",
          "format replaces placeholders");
    Check(catalog.Format("safety.confirm_critical", {"{0}"}) == "Confirm critical action: {0}",
          "single-pass formatting avoids recursion");
    Check(catalog.Format("storage.capacity", {"10 GB"}) == "10 GB free of {1}",
          "missing placeholder left intact");

    // UTF-8 accepted in registered locales.
    Check(catalog.RegisterLocale("es", {{"nav.home", "Inicio"}, {"nav.reboot", "Reinici\xc3\xb3"}}).ok(),
          "utf8 locale accepted");
    Check(catalog.SetActiveLocale("es").ok() &&
              catalog.Translate("nav.reboot") == "Reinici\xc3\xb3",
          "utf8 string preserved");

    auto locales = catalog.RegisteredLocales();
    Check(locales.size() == 4, "four registered locales");

    std::cout << "All localization tests passed\n";
    return 0;
}
