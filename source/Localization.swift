import Foundation

/// The user's explicit choice takes precedence over the system language.
enum AppLanguage: String, CaseIterable {
    case en
    case ru

    static let preferenceKey = "HWoW.AppLanguage"
    private static let stateLock = NSLock()
#if os(Windows)
    // Keep the Windows preference path in Win32. Foundation CFPreferences
    // assumes GetAllUsersProfileDirectoryW succeeds; Wine can fail that query
    // and trigger an invalid UTF-16 length during UserDefaults initialization.
    private static var selected: AppLanguage = {
        let stored = hw_preferences_language()
        return resolve(preference: stored == 1 ? "en" : stored == 2 ? "ru" : nil,
                       preferredLanguages: [hw_preferences_system_russian() != 0 ? "ru" : "en"])
    }()
#else
    private static var selected = resolve(preference: UserDefaults.standard.string(forKey: preferenceKey),
                                          preferredLanguages: Locale.preferredLanguages)
#endif

    static var current: AppLanguage {
        stateLock.lock()
        defer { stateLock.unlock() }
        return selected
    }

    static func resolve(preference: String?, preferredLanguages: [String]) -> AppLanguage {
        if let preference, let explicit = AppLanguage(rawValue: preference) { return explicit }
        return preferredLanguages.first?.lowercased().hasPrefix("ru") == true ? .ru : .en
    }

#if os(Windows)
    static func select(_ language: AppLanguage, defaults: UserDefaults? = nil) {
        stateLock.lock()
        selected = language
        stateLock.unlock()
        if let defaults {
            // An explicit isolated suite remains available to the tests.
            defaults.set(language.rawValue, forKey: preferenceKey)
        } else {
            hw_preferences_set_language(language == .en ? 1 : 2)
        }
    }
#else
    static func select(_ language: AppLanguage, defaults: UserDefaults = .standard) {
        stateLock.lock()
        selected = language
        stateLock.unlock()
        defaults.set(language.rawValue, forKey: preferenceKey)
    }
#endif

    var usesEnglish: Bool { self == .en }
    var numberLocale: Locale { Locale(identifier: self == .ru ? "ru_RU" : "en_US_POSIX") }
}

/// Indexed placeholders keep translated word order independent of interpolation.
/// Substitute once, so placeholder-like text in user/catalog values stays literal.
func L(_ russian: String, _ arguments: String...) -> String {
    let template = AppLanguage.current.usesEnglish ? (englishStrings[russian] ?? russian) : russian
    guard !arguments.isEmpty else { return template }
    let expression = try! NSRegularExpression(pattern: "\\{([0-9]+)\\}")
    let source = template as NSString
    let result = NSMutableString(string: template)
    for match in expression.matches(in: template, range: NSRange(location: 0, length: source.length)).reversed() {
        guard let index = Int(source.substring(with: match.range(at: 1))), arguments.indices.contains(index) else { continue }
        result.replaceCharacters(in: match.range, with: arguments[index])
    }
    return result as String
}

/// Keep the catalog's full Double precision when filling editable XYZ fields.
func localizedCoordinate(_ value: Double) -> String {
    let source = String(value)
    let text = source.hasSuffix(".0") ? String(source.dropLast(2)) : source
    return AppLanguage.current == .ru ? text.replacingOccurrences(of: ".", with: ",") : text
}

private let englishStrings: [String: String] = [
    "Остров ГМ": "GM Island",
    "Особые места": "Special places",
    "Калимдор": "Kalimdor",
    "Остров ГМ в Калимдоре.": "GM Island in Kalimdor.",
    "Выбери запущенный WoW.": "Select a running WoW client.",
    "Не удалось подготовить приложение.": "Could not initialize the application.",
    "Ищу запущенный WoW…": "Looking for a running WoW client…",
    "Запусти WoW и нажми обновить.": "Start WoW, then click Refresh.",
    "Выбери WoW и нажми «Подключить».": "Select WoW, then click Connect.",
    "Подключаюсь и ищу скорость персонажа…": "Connecting and locating the character's speed…",
    "Возвращаю исходные настройки движения…": "Restoring the original movement settings…",
    "Повторно ищу скорость персонажа…": "Locating the character's speed again…",
    "Проверяю координаты персонажа…": "Checking the character's coordinates…",
    "Включаю ускорение бега и полёта…": "Enabling run and flight speed…",
    "Возвращаю исходные скорости…": "Restoring the original speeds…",
    "Включаю подъём по склонам…": "Enabling slope climbing…",
    "Возвращаю обычный подъём…": "Restoring the original step height…",
    "Включаю полёт…": "Enabling flight…",
    "Выключаю полёт…": "Disabling flight…",
    "Считываю позицию персонажа…": "Reading the character's position…",
    "Проверяю точку и перемещаю персонажа…": "Checking the destination and moving the character…",
    "Обновить список": "Refresh list",
    "Подключить": "Connect",
    "Повторить поиск": "Find character again",
    "Определение персонажа · шаг 1 из 2": "Identify character · step 1 of 2",
    "Стоя на месте, введи команду в чат игры и перенеси X и Y в поля ниже.": "Stand still, enter this command in game chat, then copy X and Y into the fields below.",
    "Проверить координаты": "Check coordinates",
    "Экспериментальный режим для крутых склонов.": "Experimental mode for steep slopes.",
    "Экспериментальный режим полёта.": "Experimental flight mode.",
    "Подключись к персонажу, чтобы включить скорость.": "Connect to your character to enable speed.",
    "НЕ ПОДКЛЮЧЕНО": "DISCONNECTED",
    "FOREVER / MIDNIGHT · ПРОТОТИП": "FOREVER / MIDNIGHT · PROTOTYPE",
    "Считать позицию": "Read position",
    "Точки текущего подключения. Телепорт пока недоступен.": "Positions belong to this session. Teleport is not available yet.",
    "Точка назначения и сохранённые точки": "Destination and saved positions",
    "Телепорт по XYZ": "Teleport to XYZ",
    "Подставить": "Fill coordinates",
    "Ищу скорость персонажа…  {0} МБ проверено": "Locating character speed…  {0} MB scanned",
    "Движение под твоим контролем": "Movement under your control",
    "Запущенные экземпляры World of Warcraft": "Running World of Warcraft clients",
    "Клиент игры": "Game client",
    "Координата X": "X coordinate",
    "Координата Y": "Y coordinate",
    "Скорость бега и полёта": "Run and flight speed",
    "Множитель скорости": "Speed multiplier",
    "Свой множитель скорости": "Custom speed multiplier",
    "Свой множитель": "Custom multiplier",
    "Бег и полёт вперёд. После смены множителя отпусти клавиши движения и начни двигаться снова.": "Forward running and flight. After changing the multiplier, release the movement keys and start moving again.",
    "Подъём по склонам": "Slope climbing",
    "Полёт": "Flight",
    "Полёт · пробный": "Flight · experimental",
    "Войди в мир пешком, без временных ускорений.\nПри отключении возвращаются исходные настройки\nскорости, подъёма и полёта.": "Enter the world on foot, without temporary speed boosts.\nDisconnecting restores the original speed,\nstep-height and flight settings.",
    "Телепорт · пробный": "Teleport · experimental",
    "Точка назначения, {0}": "Destination, {0}",
    "Точка {0} · пусто": "Position {0} · empty",
    "Сохранить": "Save",
    "Перейти": "Go",
    "Точки не сохраняются после закрытия приложения.": "Saved positions are cleared when the application closes.",
    "Поиск места: русское или английское название": "Find a place by its English or Russian name",
    "Категория мест": "Location category",
    "Карта мест": "Location map",
    "Место": "Location",
    "Карта": "Map",
    "Каталог мест": "Location catalog",
    "Все категории": "All categories",
    "Все карты": "All maps",
    "Текущая карта": "Current map",
    "{0} из {1} мест": "{0} of {1} locations",
    "0 готовых мест для {0}": "No presets for {0}",
    " · сначала считай текущую позицию": " · read your current position first",
    "Свои координаты": "Custom coordinates",
    "Для {0} готовых точек пока нет. Используй XYZ или сохранённые точки.": "There are no presets for {0} yet. Use XYZ or saved positions.",
    "Место не выбрано": "No location selected",
    "Измени поиск или фильтр, чтобы найти нужное место.": "Change the search or filters to find a location.",
    "Выбери место из списка.": "Select a location from the list.",
    "{0} · карта {1}\n{2}": "{0} · map {1}\n{2}",
    "\nДо точки — телепорт; между картами — портал или транспорт.": "\nTeleport to the stop; use a portal or transport to travel between maps.",
    "Сначала считай позицию на нужной карте.": "Read your position on the required map first.",
    "Восточных королевств": "the Eastern Kingdoms",
    "Калимдора": "Kalimdor",
    "Запределья": "Outland",
    "Нордскола": "Northrend",
    "карты «{0}»": "the {0} map",
    "Сначала доберись до {0}: переход между картами выполняет портал или транспорт.": "Travel to {0} first: use a portal or transport to change maps.",
    "Координаты подставлены. Переход — по кнопке «Телепорт по XYZ».": "Coordinates filled. Click Teleport to XYZ to move.",
    "Подставь координаты в X, Y и Z. Переход — по кнопке «Телепорт по XYZ».": "Fill X, Y and Z, then click Teleport to XYZ to move.",
    "WoW не запущен": "WoW is not running",
    "{0} {1} · ПРОТОТИП": "{0} {1} · PROTOTYPE",
    "Отключить": "Disconnect",
    "Определение персонажа · шаг {0} из 2": "Identify character · step {0} of 2",
    "Пройди несколько шагов, остановись и снова выполни команду. Введи новые X и Y.": "Walk a few steps, stop, then run the command again. Enter the new X and Y.",
    "Возврат не подтверждён. Выключи подъём, чтобы повторить.": "Restoration is unconfirmed. Turn slope climbing off to retry.",
    "Экспериментальный режим включён. Повышает высоту шага. Проверь на крутом склоне.": "Experimental mode is enabled. Increases step height; try it on a steep slope.",
    "Экспериментальный режим. Повышает высоту шага. Проверь на крутом склоне.": "Experimental mode. Increases step height; try it on a steep slope.",
    "Режим недоступен для этого состояния персонажа.": "This mode is unavailable in the character's current state.",
    "Подключись к персонажу, чтобы включить подъём.": "Connect to your character to enable slope climbing.",
    "Ожидаю выхода из полёта. Приземлись и повтори выключение.": "Waiting for flight to end. Land, then try turning flight off again.",
    "В воздухе. Приземлись перед выключением.": "Airborne. Land before turning flight off.",
    "Полёт разрешён. Нажми прыжок для взлёта.": "Flight is enabled. Jump to take off.",
    "Игра сняла разрешение после взлёта. Полёт остановлен; можно повторить попытку на земле.": "The game withdrew flight permission after takeoff. Flight stopped; you can retry on the ground.",
    "Пробный режим. Включи и нажми прыжок для взлёта. Выключай после приземления.": "Experimental mode. Enable it and jump to take off. Turn it off after landing.",
    "Подключись к персонажу, чтобы включить полёт.": "Connect to your character to enable flight.",
    "НУЖНО ВЫКЛЮЧИТЬ": "RESTORE REQUIRED",
    "ЭФФЕКТЫ ВКЛЮЧЕНЫ": "EFFECTS ENABLED",
    "СКОРОСТЬ ВКЛЮЧЕНА": "SPEED ENABLED",
    "ПОДЪЁМ ВКЛЮЧЁН": "CLIMB ENABLED",
    "В ВОЗДУХЕ": "AIRBORNE",
    "ПОЛЁТ РАЗРЕШЁН": "FLIGHT ENABLED",
    "ПОДКЛЮЧЕНО": "CONNECTED",
    "КАЛИБРОВКА": "CALIBRATION",
    "ПОИСК": "SEARCHING",
    "НУЖЕН ПОИСК": "SEARCH REQUIRED",
    "Считано: X {0} · Y {1} · Z {2}": "Read: X {0} · Y {1} · Z {2}",
    "Подключись к персонажу, чтобы считать позицию.": "Connect to your character to read its position.",
    "Приложение завершает подключение.": "The application is ending the session.",
    "Сначала выключи режимы, ожидающие возврата.": "Turn off the modes awaiting restoration first.",
    "Сначала нажми «Считать позицию». Сохранённые точки работают в пределах текущей карты.": "Click Read position first. Saved positions work only within the current map.",
    "В пределах текущей карты. Остановись и отпусти клавиши движения. После перехода начни двигаться, чтобы обновить положение.": "Current map only. Stop and release the movement keys. Start moving after teleporting to update your position.",
    "Остановись и отпусти клавиши движения: нужна неподвижность на земле или в обычном полёте. После смены карты считай позицию заново.": "Stop and release the movement keys: remain still on the ground or in regular flight. Read your position again after changing maps.",
    "Точка {0} · X {1}\nY {2} · Z {3}": "Position {0} · X {1}\nY {2} · Z {3}",
    "Возврат скоростей не подтверждён. Выключи ускорение, чтобы повторить.": "Speed restoration is unconfirmed. Turn speed off to retry.",
    " при включении": " when enabled",
    "Бег: {0} · Полёт: {1} ед./с{2}\nОбычно — бег: {3} · полёт: {4}": "Run: {0} · Flight: {1} units/s{2}\nOriginal — run: {3} · flight: {4}",
    "Сначала определи своего персонажа по координатам выше.": "Identify your character using the coordinates above first.",
    "Поле скорости ещё не определено. Можно повторить поиск.": "The speed field has not been found yet. You can search again.",
    "От {0} до {1}×": "{0} to {1}×",
    "Введи число от {0} до {1}": "Enter a number from {0} to {1}",
    "Скрыть точки и координаты": "Hide positions and coordinates",
    "О H-WoW Local": "About H-WoW Local",
    "Завершить H-WoW Local": "Quit H-WoW Local",
    "Возврат настроек движения не подтверждён": "Movement restoration is unconfirmed",
    "Останься в приложении. Приземлись и повтори выключение полёта.": "Keep the application open. Land, then try turning flight off again.",
    "Не удалось подтвердить возврат скорости, подъёма по склонам или полёта. Можно остаться в приложении и повторить выключение нужного режима.": "Could not confirm restoration of speed, step height or flight. Keep the application open and try turning the affected mode off again.",
    "Остаться": "Keep open",
    "Закрыть приложение": "Close application",
    "Язык": "Language",
    "Сначала отключись от игры, чтобы сменить язык.": "Disconnect from the game before changing the language.",
    "Дождись завершения операции, чтобы сменить язык.": "Wait for the current operation to finish before changing the language.",
    "Переключаю язык…": "Changing language…",
]
