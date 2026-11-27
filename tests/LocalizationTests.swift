import Foundation

@main
struct HWoWLocalizationTests {
    static func main() {
        precondition(AppLanguage.resolve(preference: nil, preferredLanguages: ["ru-RU"]) == .ru)
        precondition(AppLanguage.resolve(preference: nil, preferredLanguages: ["en-US", "ru-RU"]) == .en)
        precondition(AppLanguage.resolve(preference: nil, preferredLanguages: []) == .en)
        precondition(AppLanguage.resolve(preference: "en", preferredLanguages: ["ru"]) == .en)
        precondition(AppLanguage.resolve(preference: "ru", preferredLanguages: ["en"]) == .ru)
        precondition(AppLanguage.resolve(preference: "invalid", preferredLanguages: ["ru"]) == .ru)
        let suite = "local.hwow.localization-tests.\(UUID().uuidString)"
        let defaults = UserDefaults(suiteName: suite)!
        defer { defaults.removePersistentDomain(forName: suite) }
        AppLanguage.select(.en, defaults: defaults)
        precondition(defaults.string(forKey: AppLanguage.preferenceKey) == "en")
        precondition(L("Подключить") == "Connect")
        precondition(L("Определение персонажа · шаг {0} из 2", "2") == "Identify character · step 2 of 2")
        precondition(L("От {0} до {1}×", "{1}", "10") == "{1} to 10×")
        precondition(String(format: "%.2f", locale: AppLanguage.current.numberLocale, 1.5) == "1.50")
        precondition(String(format: "%g×", locale: AppLanguage.current.numberLocale, 1.25) == "1.25×")
        precondition(localizedCoordinate(13.2022) == "13.2022")
        precondition(localizedCoordinate(-4340.67) == "-4340.67")
        precondition(localizedCoordinate(4) == "4")
        AppLanguage.select(.ru, defaults: defaults)
        precondition(defaults.string(forKey: AppLanguage.preferenceKey) == "ru")
        precondition(L("Подключить") == "Подключить")
        precondition(L("Определение персонажа · шаг {0} из 2", "2") == "Определение персонажа · шаг 2 из 2")
        precondition(String(format: "%.2f", locale: AppLanguage.current.numberLocale, 1.5) == "1,50")
        precondition(String(format: "%g×", locale: AppLanguage.current.numberLocale, 1.25) == "1,25×")
        precondition(localizedCoordinate(13.2022) == "13,2022")
        precondition(localizedCoordinate(-4340.67) == "-4340,67")
        precondition(localizedCoordinate(4) == "4")
        print("Language defaults, persisted choice, indexed messages and decimal separators passed.")
    }
}
