import Foundation
import Dispatch

private let uiCompletionMessage: UInt32 = 0x8001
private var currentWindowsApplication: WindowsApplication?

private func T(_ russian: String, _ english: String) -> String {
    AppLanguage.current.usesEnglish ? english : russian
}
private func wide<Result>(_ value: String, _ body: (UnsafePointer<UInt16>) -> Result) -> Result {
#if HWOW_LEGACY_UTF16
    // Diagnostic-only before/after fixture. Never enabled in the shipped app.
    Array(value.utf16).withUnsafeBufferPointer { buffer in
        var terminated = Array(buffer)
        terminated.append(0)
        return terminated.withUnsafeBufferPointer { body($0.baseAddress!) }
    }
#else
    // Win32 consumes the buffer synchronously. Swift provides the terminator
    // and keeps the transcoded storage alive for the complete call. Avoid the
    // UTF16View -> Array exact-count specialization that trapped on a dynamic
    // engine status string in the Windows preview.
    value.withCString(encodedAs: UTF16.self, body)
#endif
}
private func number(_ value: Float, digits: Int = 2) -> String {
    String(format: "%.*f", locale: AppLanguage.current.numberLocale, digits, Double(value))
}
private func cName(_ process: HWProcess) -> String {
    var copy = process
    return withUnsafePointer(to: &copy.name) {
        $0.withMemoryRebound(to: CChar.self, capacity: 128) { String(cString: $0) }
    }
}

private enum ID {
    static let title = 10, subtitle = 11, languageLabel = 12, language = 13
    static let clientLabel = 20, client = 21, refresh = 22, connect = 23, cancel = 24, badge = 25
    static let speedTitle = 30, speed = 31, multiplier = 32, speeds = 33, slider = 34
    static let presetBase = 40, customLabel = 50, custom = 51, apply = 52, speedHelp = 53
    static let climb = 60, climbHint = 61, fly = 62, flyHint = 63
    static let positionTitle = 70, readPosition = 71, position = 72
    static let xLabel = 73, x = 74, yLabel = 75, y = 76, zLabel = 77, z = 78, teleport = 79
    static let savedLabelBase = 90, saveBase = 100, goBase = 110
    static let catalogTitle = 120, search = 121, category = 122, map = 123, locations = 124
    static let locationDescription = 125, fill = 126, count = 127, addLocation = 128, editLocation = 129
    static let status = 130, deleteLocation = 131
    static let divider = 140
}

private enum EditorID {
    static let save = 1, cancel = 2, name = 200, category = 201, mapID = 202, mapName = 203
    static let x = 204, y = 205, z = 206, description = 207, family = 208
    static let current = 209, reset = 210, error = 211, reload = 212
}

private struct EngineSnapshot {
    var attached = false, ready = false, active = false, pendingRestore = false
    var speedReady = false, flyReady = false, flyActive = false, teleportReady = false
    var speedPendingRestore = false, flyPendingRestore = false
    var pid: Int32 = 0, build: Int32 = 0
    var currentMapID: UInt32?
    var generation: UInt64 = 0
    var multiplier: Float = 2, run: Float = 0, flight: Float = 0
    var message = ""

    init() {}
    init(_ engine: OpaquePointer) {
        attached = hw_engine_is_attached(engine) != 0
        ready = hw_engine_is_ready(engine) != 0
        speedReady = hw_engine_is_speed_ready(engine) != 0
        active = hw_engine_is_active(engine) != 0
        pendingRestore = hw_engine_has_pending_restore(engine) != 0
        speedPendingRestore = hw_engine_has_speed_pending_restore(engine) != 0
        flyPendingRestore = hw_engine_has_fly_pending_restore(engine) != 0
        flyReady = hw_engine_is_fly_ready(engine) != 0
        flyActive = hw_engine_is_fly_active(engine) != 0
        teleportReady = hw_engine_is_teleport_ready(engine) != 0
        pid = hw_engine_pid(engine)
        build = hw_engine_build(engine)
        var mapID: UInt32 = 0
        if hw_windows_current_map(engine, &mapID) != 0 { currentMapID = mapID }
        generation = hw_engine_position_generation(engine)
        multiplier = hw_engine_multiplier(engine)
        run = hw_engine_current_speed(engine)
        flight = hw_engine_current_flight_speed(engine)
        if let message = hw_engine_message(engine) { self.message = String(cString: message) }
    }
}

private final class WindowsApplication {
    private(set) var window: UInt = 0
    private var controls: [Int: UInt] = [:]
    private var controlsCreated = true
    private var fonts: [UInt] = []
    private let worker = DispatchQueue(label: "local.hwow.windows.engine")
    private let completionLock = NSLock()
    private var completions: [() -> Void] = []
    private var engine: OpaquePointer?
    private var snapshot = EngineSnapshot()
    private var busy = false, tickPending = false, closing = false, closed = false, updating = false
    private var notice: String?
    private var processes: [HWProcess] = []
    private var selectedPID: Int32?
    private var multiplier: Float = 2
    private var lastPosition: HWPosition?
    private var saved: [HWPosition?] = [nil, nil, nil]
    private var catalog: [TeleportLocation] = []
    private var catalogStore: TeleportCatalogStore?
    private var smokeCatalogDirectory: URL?
    private var visibleLocations: [TeleportLocation] = []
    private var selectedLocationID: String?
    private var categoryKeys: [String?] = [nil]
    private var mapKeys: [UInt32?] = [nil]
    private var categorySelection: String?
    private var mapSelection: UInt32?
    private var editorWindow: UInt = 0
    private var editorControls: [Int: UInt] = [:]
    private var editorDraft: TeleportLocation?
    private var editorIsNew = false
    private var editorSession: UInt64 = 0
    private let presets: [Float] = [1.25, 1.5, 2, 3, 5, 10]
    private let smokeTest = CommandLine.arguments.contains("--smoke-test")
        || CommandLine.arguments.contains("--smoke-ui-states")
    private let smokeUIStates = CommandLine.arguments.contains("--smoke-ui-states")
    private var smokeTicks = 0
    private(set) var smokeExitStatus: Int32 = 0

    init() {
        engine = worker.sync {
            guard let result = hw_engine_create() else { return nil }
            hw_engine_set_language(result, AppLanguage.current.usesEnglish ? 1 : 0)
            return result
        }
        if let engine { snapshot = worker.sync { EngineSnapshot(engine) } }
        loadCatalog()
    }

    func open() -> Bool {
        window = wide("H-WoW Local · Windows") { hw_ui_make_window($0, 1120, 850) }
        guard window != 0 else { return false }
        buildControls()
        guard controlsCreated else { hw_ui_destroy(window); return false }
        guard !smokeTest || !catalog.isEmpty else { hw_ui_destroy(window); return false }
        localize()
        layout()
        if !smokeUIStates { refreshProcesses() }
        hw_ui_timer(window)
        hw_ui_show(window)
        return true
    }

    private func loadCatalog() {
        let executable = URL(fileURLWithPath: CommandLine.arguments.first ?? ".").standardizedFileURL
        let directory = executable.deletingLastPathComponent()
        let candidates = [directory.appendingPathComponent("resources/TeleportLocations.json"),
                          directory.appendingPathComponent("TeleportLocations.json")]
        for path in candidates {
            if let data = try? Data(contentsOf: path),
               let decoded = try? JSONDecoder().decode(TeleportCatalog.self, from: data) {
                let userFileURL: URL?
                if smokeTest {
                    let directory = FileManager.default.temporaryDirectory
                        .appendingPathComponent("hwow-ui-catalog-" + UUID().uuidString, isDirectory: true)
                    smokeCatalogDirectory = directory
                    userFileURL = directory.appendingPathComponent("teleports.json")
                } else { userFileURL = nil }
                let store = TeleportCatalogStore(bundledLocations: decoded.locations, userFileURL: userFileURL)
                catalogStore = store
                catalog = store.locations
                if let error = store.loadError {
                    notice = T("Не удалось прочитать личные точки: ", "Could not load personal destinations: ")
                        + error.localizedDescription
                }
                return
            }
        }
        notice = T("Не удалось загрузить каталог точек рядом с приложением.",
                   "Could not load the destination catalog next to the app.")
    }

    private func make(_ id: Int, kind: Int32 = 0, font: UInt) {
        let handle = wide("") { hw_ui_control(window, Int32(id), kind, $0) }
        if handle == 0 { controlsCreated = false }
        controls[id] = handle
        hw_ui_set_font(handle, font)
    }

    private func buildControls() {
        let regular = hw_ui_font(window, 10, 0), heading = hw_ui_font(window, 14, 1)
        let title = hw_ui_font(window, 25, 1), large = hw_ui_font(window, 35, 0)
        fonts = [regular, heading, title, large]
        for id in [ID.subtitle, ID.languageLabel, ID.clientLabel, ID.badge, ID.speeds,
                   ID.customLabel, ID.speedHelp, ID.climbHint, ID.flyHint, ID.position,
                   ID.xLabel, ID.yLabel, ID.zLabel, ID.locationDescription, ID.count, ID.status] {
            make(id, font: regular)
        }
        make(ID.title, font: title)
        for id in [ID.speedTitle, ID.positionTitle, ID.catalogTitle] { make(id, font: heading) }
        make(ID.multiplier, font: large)
        for id in [ID.language, ID.client, ID.category, ID.map] { make(id, kind: 4, font: regular) }
        for id in [ID.refresh, ID.connect, ID.cancel, ID.apply, ID.readPosition,
                   ID.teleport, ID.fill, ID.addLocation, ID.editLocation,
                   ID.deleteLocation] { make(id, kind: 1, font: regular) }
        for id in [ID.speed, ID.climb, ID.fly] { make(id, kind: 2, font: regular) }
        for id in [ID.custom, ID.x, ID.y, ID.z, ID.search] { make(id, kind: 3, font: regular) }
        make(ID.slider, kind: 6, font: regular)
        hw_ui_slider_range(control(ID.slider), 100, 1000)
        hw_ui_slider_position(control(ID.slider), 200)
        make(ID.locations, kind: 5, font: regular)
        for index in presets.indices { make(ID.presetBase + index, kind: 1, font: regular) }
        for index in saved.indices {
            make(ID.savedLabelBase + index, font: regular)
            make(ID.saveBase + index, kind: 1, font: regular)
            make(ID.goBase + index, kind: 1, font: regular)
        }
        make(ID.divider, kind: 7, font: regular)
        set(ID.custom, number(multiplier))
    }

    private func control(_ id: Int) -> UInt { controls[id] ?? 0 }
    private func set(_ id: Int, _ value: String) { wide(value) { hw_ui_text(control(id), $0) } }
    private func text(_ id: Int) -> String {
        var buffer = [UInt16](repeating: 0, count: 4096)
        let count = hw_ui_get_text(control(id), &buffer, Int32(buffer.count))
        return String(decoding: buffer.prefix(max(0, Int(count))), as: UTF16.self)
    }
    private func enable(_ id: Int, _ enabled: Bool) { hw_ui_enable(control(id), enabled ? 1 : 0) }
    private func move(_ id: Int, _ x: Int, _ y: Int, _ width: Int, _ height: Int) {
        hw_ui_move(control(id), Int32(x), Int32(y), Int32(max(1, width)), Int32(max(1, height)))
    }
    private func combo(_ id: Int, _ values: [String], selected: Int) {
        hw_ui_combo_reset(control(id))
        for value in values { wide(value) { hw_ui_combo_add(control(id), $0) } }
        hw_ui_combo_select(control(id), Int32(selected))
    }

    private func localize() {
        updating = true
        defer { updating = false }
        set(ID.title, "H-WoW Local")
        set(ID.subtitle, T("Движение под твоим контролем · Windows x64", "Movement under your control · Windows x64"))
        set(ID.languageLabel, T("Язык", "Language"))
        combo(ID.language, ["English", "Русский"], selected: AppLanguage.current == .en ? 0 : 1)
        set(ID.clientLabel, L("Клиент игры"))
        set(ID.refresh, T("Обновить", "Refresh"))
        set(ID.cancel, T("Отмена", "Cancel"))
        set(ID.speedTitle, L("Скорость бега и полёта"))
        set(ID.speed, T("Включить", "Enable"))
        for (index, value) in presets.enumerated() {
            let formatted = localizedCoordinate(Double(value))
            set(ID.presetBase + index, formatted + "×")
        }
        set(ID.customLabel, L("Свой множитель"))
        set(ID.apply, T("Применить", "Apply"))
        set(ID.speedHelp, L("Бег и полёт вперёд. После смены множителя отпусти клавиши движения и начни двигаться снова."))
        set(ID.climb, T("Подъём по склонам · недоступен", "Slope climbing · unavailable"))
        set(ID.climbHint, T("Эта функция пока не работает.", "This feature currently does not work."))
        set(ID.fly, L("Полёт · пробный"))
        set(ID.flyHint, T("Требует отдельной проверки профиля Windows.", "Requires a separately verified Windows profile."))
        set(ID.positionTitle, T("Позиция и телепорт", "Position and teleport"))
        set(ID.readPosition, L("Считать позицию"))
        set(ID.xLabel, "X"); set(ID.yLabel, "Y"); set(ID.zLabel, "Z")
        set(ID.teleport, L("Телепорт по XYZ"))
        set(ID.catalogTitle, T("Каталог телепортов", "Teleport catalog"))
        set(ID.fill, L("Подставить"))
        set(ID.addLocation, T("Добавить", "Add"))
        set(ID.editLocation, T("Изменить", "Edit"))
        set(ID.deleteLocation, T("Удалить", "Delete"))
        for index in saved.indices {
            set(ID.saveBase + index, T("Сохранить", "Save"))
            set(ID.goBase + index, T("Перейти", "Go"))
        }
        repopulateProcesses()
        configureFilters()
        render()
    }

    private func layout() {
        guard window != 0, !controls.isEmpty else { return }
        let width = Int(hw_ui_client_width(window)), height = Int(hw_ui_client_height(window))
        let left = 24, leftWidth = 420, right = 476, rightWidth = max(400, width - right - 24)
        move(ID.title, left, 16, 660, 48)
        move(ID.subtitle, left + 2, 68, 750, 28)
        move(ID.languageLabel, width - 204, 24, 68, 24)
        move(ID.language, width - 136, 20, 112, 150)
        move(ID.clientLabel, left, 112, 380, 24)
        move(ID.badge, width - 430, 112, 406, 24)
        move(ID.client, left, 140, width - 336, 220)
        move(ID.refresh, width - 300, 139, 86, 30)
        move(ID.connect, width - 204, 139, 90, 30)
        move(ID.cancel, width - 104, 139, 80, 30)
        move(ID.divider, left, 182, width - 48, 2)
        move(ID.speedTitle, left, 202, leftWidth - 106, 30)
        move(ID.speed, left + leftWidth - 100, 204, 100, 26)
        move(ID.multiplier, left + 8, 240, 310, 62)
        move(ID.speeds, left + 8, 310, leftWidth - 8, 24)
        move(ID.slider, left, 340, leftWidth, 32)
        for index in presets.indices { move(ID.presetBase + index, left + index * 70, 382, 64, 30) }
        move(ID.customLabel, left, 428, 158, 24)
        move(ID.custom, left + 160, 424, 98, 29)
        move(ID.apply, left + 270, 424, 146, 30)
        move(ID.speedHelp, left, 466, leftWidth, 48)
        move(ID.climb, left, 524, leftWidth, 24)
        move(ID.climbHint, left + 22, 552, leftWidth - 22, 24)
        move(ID.fly, left, 588, leftWidth, 24)
        move(ID.flyHint, left + 22, 616, leftWidth - 22, 38)
        move(ID.positionTitle, right, 202, rightWidth - 156, 30)
        move(ID.readPosition, right + rightWidth - 150, 202, 150, 30)
        move(ID.position, right, 242, rightWidth, 26)
        let fieldWidth = max(80, (rightWidth - 72) / 3)
        for (index, pair) in [(ID.xLabel, ID.x), (ID.yLabel, ID.y), (ID.zLabel, ID.z)].enumerated() {
            let x = right + index * (fieldWidth + 24)
            move(pair.0, x, 284, 18, 24)
            move(pair.1, x + 20, 278, fieldWidth, 30)
        }
        move(ID.teleport, right, 322, rightWidth, 32)
        for index in saved.indices {
            let y = 370 + index * 34
            move(ID.savedLabelBase + index, right, y + 4, rightWidth - 190, 26)
            move(ID.saveBase + index, right + rightWidth - 180, y, 90, 28)
            move(ID.goBase + index, right + rightWidth - 82, y, 82, 28)
        }
        move(ID.catalogTitle, right, 490, rightWidth - 288, 28)
        move(ID.addLocation, right + rightWidth - 280, 488, 88, 28)
        move(ID.editLocation, right + rightWidth - 184, 488, 88, 28)
        move(ID.deleteLocation, right + rightWidth - 88, 488, 88, 28)
        move(ID.search, right, 528, rightWidth, 28)
        move(ID.category, right, 568, (rightWidth - 12) / 2, 230)
        move(ID.map, right + (rightWidth + 12) / 2, 568, (rightWidth - 12) / 2, 230)
        let listHeight = max(85, height - 568 - 230)
        move(ID.locations, right, 608, rightWidth, listHeight)
        move(ID.count, right, 612 + listHeight, rightWidth - 126, 24)
        move(ID.fill, right + rightWidth - 120, 612 + listHeight, 120, 28)
        move(ID.locationDescription, left, 674, leftWidth, max(70, height - 764))
        move(ID.status, left, height - 72, width - 48, 60)
    }

    private func postUI(_ completion: @escaping () -> Void) {
        completionLock.lock()
        completions.append(completion)
        completionLock.unlock()
        hw_ui_post(window, uiCompletionMessage)
    }

    private func deliverCompletions() {
        completionLock.lock()
        let pending = completions
        completions.removeAll()
        completionLock.unlock()
        for completion in pending { completion() }
    }

    /// Render the post-connect refusal path without opening any game process.
    /// Use dynamic C-string round trips, matching engine status ingestion, then
    /// verify the text actually stored by the native Win32 status control.
    private func exerciseSmokeUIState(unicode: Bool, readOnlyReady: Bool = false) {
        let baseline = readOnlyReady ? T(
            "Профиль чтения подтверждён. Координаты персонажа доступны; изменение скорости, полёт и телепорт ещё не подтверждены и отключены.",
            "The read-only profile is verified. Character coordinates are available; speed changes, flight and teleport are not yet verified and remain disabled.") : T(
            "Файл клиента распознан, но Windows-профиль памяти ещё не подтверждён. Чтение персонажа и функции движения недоступны.",
            "Client file recognized, but its Windows memory layout is not verified yet. Character reads and movement controls are unavailable.")
        let source = baseline + (unicode ? " · Кириллица / Unicode 🐉𐐷👩🏽‍💻" : "")
        let dynamic = source.withCString { String(cString: $0) }
        var state = EngineSnapshot()
        state.attached = true
        state.ready = readOnlyReady
        state.speedReady = false
        state.flyReady = false
        state.teleportReady = false
        state.pid = 54046 // Synthetic UI data only: no attach or process API call.
        state.build = 68974
        state.message = dynamic
        notice = nil
        accept(state)
        configureFilters()
        let disabled = [ID.speed, ID.slider, ID.custom, ID.apply, ID.fly, ID.teleport, ID.fill,
                        ID.x, ID.y, ID.z, ID.climb, ID.language, ID.client]
            + presets.indices.map { ID.presetBase + $0 }
        let controlsSafe = disabled.allSatisfy { hw_ui_enabled(control($0)) == 0 }
            && hw_ui_enabled(control(ID.connect)) != 0
            && (hw_ui_enabled(control(ID.readPosition)) != 0) == readOnlyReady
        let textMatches = text(ID.status) == dynamic
        if !controlsSafe || !textMatches { smokeExitStatus = 2 }
        let result = controlsSafe && textMatches ? "passed" : "FAILED"
        let label = readOnlyReady ? "read-only profile Unicode status"
            : unicode ? "connected Unicode status" : "connected discovery-refused status"
        ("UI regression " + label + " [" + AppLanguage.current.rawValue + "]: " + result)
            .withCString { hw_ui_smoke_note($0) }
    }

    /// Positive UI-only capability check. The real engine remains unattached;
    /// this never clicks a control or calls a movement operation.
    private func exerciseExperimentalUIState() {
        var state = EngineSnapshot()
        state.attached = true
        state.ready = true
        state.speedReady = true
        state.teleportReady = true
        state.pid = 54046
        state.build = 68974
        state.currentMapID = 1
        state.generation = 7
        state.message = T("Проверка интерфейса экспериментальных функций без подключения к игре.",
                          "Testing experimental UI capabilities without connecting to a game.")
        notice = nil
        accept(state)
        configureFilters()
        let speedControls = [ID.speed, ID.slider, ID.custom, ID.apply, ID.readPosition]
            + presets.indices.map { ID.presetBase + $0 }
        let speedsEnabled = speedControls.allSatisfy { hw_ui_enabled(control($0)) != 0 }
        let teleportBeforeRead = hw_ui_enabled(control(ID.teleport)) == 0
            && hw_ui_enabled(control(ID.fill)) == 0

        let destination = visibleLocations.first(where: { $0.isAvailable })
        var position = HWPosition()
        position.x = 1; position.y = 2; position.z = 3
        position.mapID = destination?.mapID ?? 1
        position.generation = state.generation
        lastPosition = position
        saved[0] = position
        selectedLocationID = destination?.id
        render()
        let teleportAfterRead = [ID.teleport, ID.x, ID.y, ID.z, ID.goBase]
            .allSatisfy { hw_ui_enabled(control($0)) != 0 }
            && hw_ui_enabled(control(ID.fill)) != 0
        let unsupportedDisabled = hw_ui_enabled(control(ID.fly)) == 0
            && hw_ui_enabled(control(ID.climb)) == 0

        state.generation += 1
        accept(state)
        let oldTokenRejected = hw_ui_enabled(control(ID.teleport)) == 0
            && hw_ui_enabled(control(ID.goBase)) == 0
            && hw_ui_enabled(control(ID.fill)) == 0
        let passed = speedsEnabled && teleportBeforeRead && teleportAfterRead
            && unsupportedDisabled && oldTokenRejected
        if !passed { smokeExitStatus = 2 }
        ("UI regression experimental capability and position-token gates ["
            + AppLanguage.current.rawValue + "]: " + (passed ? "passed" : "FAILED"))
            .withCString { hw_ui_smoke_note($0) }
    }

    /// Verify map zero, unknown-map invalidation and manual disconnected
    /// browsing using synthetic snapshots only. Never reads a game position.
    private func exerciseMapScopeUIState() {
        var state = EngineSnapshot()
        state.attached = true
        state.pid = 54046
        state.build = 68974
        state.currentMapID = 1
        state.generation = 11
        state.message = T("Проверка фильтра текущей карты без подключения к игре.",
                          "Testing the current-map filter without connecting to a game.")
        categorySelection = nil
        mapSelection = nil
        set(ID.search, "")
        accept(state)
        configureFilters()
        let mapOne = !visibleLocations.isEmpty && visibleLocations.allSatisfy { $0.mapID == 1 }
            && hw_ui_enabled(control(ID.map)) == 0

        var intersection = false
        if let location = visibleLocations.first(where: { $0.isAvailable }) {
            categorySelection = location.category
            set(ID.search, location.nameEn ?? location.name)
            configureFilters()
            intersection = visibleLocations.contains(where: { $0.id == location.id })
                && visibleLocations.allSatisfy { $0.mapID == 1 && $0.category == location.category }
            set(ID.search, location.name.uppercased())
            filterLocations()
            intersection = intersection && visibleLocations.contains(where: { $0.id == location.id })
                && visibleLocations.allSatisfy { $0.mapID == 1 && $0.category == location.category }
            selectedLocationID = location.id
        }
        var oldPosition = HWPosition()
        oldPosition.x = 123; oldPosition.y = 456; oldPosition.z = 789
        oldPosition.mapID = 1; oldPosition.generation = state.generation
        lastPosition = oldPosition
        saved[0] = oldPosition
        for (id, value) in [(ID.x, "123"), (ID.y, "456"), (ID.z, "789")] { set(id, value) }

        state.currentMapID = 0
        state.generation += 1
        accept(state)
        let staleCleared = lastPosition == nil && saved.allSatisfy { $0 == nil }
            && [ID.x, ID.y, ID.z].allSatisfy { text($0).isEmpty }
        categorySelection = nil
        set(ID.search, "")
        configureFilters()
        let mapZero = !visibleLocations.isEmpty && visibleLocations.allSatisfy { $0.mapID == 0 }
            && mapKeys == [.some(0)] && hw_ui_enabled(control(ID.map)) == 0

        state.currentMapID = nil
        state.generation += 1
        accept(state)
        let unknownEmpty = visibleLocations.isEmpty && selectedLocationID == nil
            && mapKeys.isEmpty && hw_ui_enabled(control(ID.map)) == 0

        state.attached = false
        state.pid = 0; state.build = 0
        accept(state)
        let disconnectedFull = visibleLocations.count == catalog.count
            && hw_ui_enabled(control(ID.map)) != 0
        mapSelection = 1
        filterLocations()
        let manualBrowse = !visibleLocations.isEmpty && visibleLocations.allSatisfy { $0.mapID == 1 }
        let passed = mapOne && intersection && staleCleared && mapZero && unknownEmpty
            && disconnectedFull && manualBrowse
        if !passed { smokeExitStatus = 2 }
        ("UI regression current-map scope and filter intersection [" + AppLanguage.current.rawValue
            + "]: " + (passed ? "passed" : "FAILED")).withCString { hw_ui_smoke_note($0) }
    }

    /// Exercise the TP completion helper without invoking any engine action.
    private func exerciseTeleportSlotUIState() {
        var state = EngineSnapshot()
        state.attached = true; state.ready = true
        state.speedReady = true; state.teleportReady = true
        state.pid = 54046; state.build = 68974; state.currentMapID = 1
        state.generation = 20
        state.message = T("Проверка сохранённых точек без подключения к игре.",
                          "Testing saved locations without connecting to a game.")
        accept(state)
        var a = HWPosition()
        a.x = 10; a.y = 20; a.z = 30; a.mapID = 1; a.generation = 20
        var b = a; b.x = 40
        var stale = a; stale.generation = 19
        let before: [HWPosition?] = [a, b, stale]
        lastPosition = a; saved = before
        var target = a; target.x = 100
        var fresh = target; fresh.generation = 21
        state.generation = 21
        accept(state) // The consumed operation token clears ordinary old UI state.
        let first = completeTeleportRefresh(fresh, target: target, savedBefore: before,
                                            expectedPID: 54046, expectedBuild: 68974)
        let kept = first && saved[0]?.x == 10 && saved[1]?.x == 40 && saved[2] == nil
            && saved[0]?.generation == 21 && saved[1]?.generation == 21
            && lastPosition?.x == 100 && hw_ui_enabled(control(ID.goBase)) != 0
        let rebound = saved
        var returnTarget = a; returnTarget.generation = 21
        var returned = returnTarget; returned.generation = 22
        state.generation = 22
        accept(state)
        let second = completeTeleportRefresh(returned, target: returnTarget, savedBefore: rebound,
                                             expectedPID: 54046, expectedBuild: 68974)
        let immediateReturn = second && lastPosition?.x == 10 && saved[1]?.x == 40
            && saved[1]?.generation == 22 && hw_ui_enabled(control(ID.goBase + 1)) != 0
        state.generation = 23
        accept(state) // An unrelated generation change must not rebind anything.
        let unrelatedCleared = lastPosition == nil && saved.allSatisfy { $0 == nil }
            && hw_ui_enabled(control(ID.goBase)) == 0
        let failedReadCleared = !completeTeleportRefresh(nil, target: returnTarget, savedBefore: rebound,
                                                        expectedPID: 54046, expectedBuild: 68974)
            && lastPosition == nil && saved.allSatisfy { $0 == nil }
        state.generation = 24
        accept(state)
        var extraInvalidation = returned; extraInvalidation.generation = 24
        let extraRejected = !completeTeleportRefresh(extraInvalidation, target: returnTarget,
            savedBefore: rebound, expectedPID: 54046, expectedBuild: 68974)
        state.currentMapID = 0; state.generation = 22
        accept(state)
        let otherMapRejected = !completeTeleportRefresh(returned, target: returnTarget,
            savedBefore: rebound, expectedPID: 54046, expectedBuild: 68974)
        state.currentMapID = nil
        accept(state)
        let unknownMapRejected = !completeTeleportRefresh(returned, target: returnTarget,
            savedBefore: rebound, expectedPID: 54046, expectedBuild: 68974)
        state.currentMapID = 1; state.pid = 54047
        accept(state)
        let changedSessionRejected = !completeTeleportRefresh(returned, target: returnTarget,
            savedBefore: rebound, expectedPID: 54046, expectedBuild: 68974)
        let passed = kept && immediateReturn && unrelatedCleared && failedReadCleared
            && extraRejected && otherMapRejected && unknownMapRejected && changedSessionRejected
        if !passed { smokeExitStatus = 2 }
        ("UI regression saved-slot continuity after confirmed teleport [" + AppLanguage.current.rawValue
            + "]: " + (passed ? "passed" : "FAILED")).withCString { hw_ui_smoke_note($0) }
    }

    /// Open real controls and persist only to the unique smoke-test directory.
    /// No process enumeration, attachment or game operation is involved.
    private func exerciseCatalogEditorUIState() {
        var state = EngineSnapshot()
        accept(state)
        categorySelection = nil; mapSelection = nil
        set(ID.search, "")
        configureFilters()
        guard let store = catalogStore else { smokeExitStatus = 2; return }
        let bundled = catalog
        openLocationEditor()
        let customID = editorDraft?.id ?? ""
        let dialogOpened = editorWindow != 0
            && hw_ui_enabled(editorControls[EditorID.current] ?? 0) == 0
        let customName = T("Моя точка 🐉", "My destination 🐉")
        editorSet(EditorID.name, "")
        let invalidKeptOpen = !saveLocationEditor() && editorWindow != 0
            && !editorText(EditorID.error).isEmpty && catalog.count == bundled.count
        editorSet(EditorID.name, customName)
        editorSet(EditorID.category, T("Мои точки", "My locations"))
        editorSet(EditorID.mapID, "0")
        editorSet(EditorID.mapName, T("Восточные королевства", "Eastern Kingdoms"))
        editorSet(EditorID.x, "10"); editorSet(EditorID.y, "20"); editorSet(EditorID.z, "30")
        let longDescription = String(repeating: "Permanent location / Личная точка. ", count: 180)
        editorSet(EditorID.description, longDescription)
        hw_ui_combo_select(editorControls[EditorID.family] ?? 0, 0)
        let added = saveLocationEditor() && editorWindow == 0
            && catalog.contains(where: { $0.id == customID && $0.mapID == 0 && $0.displayName == customName })
        let reloaded = TeleportCatalogStore(bundledLocations: bundled, userFileURL: store.userFileURL)
        let survivesRestart = reloaded.locations.contains(where: {
            $0.id == customID && $0.x == 10 && $0.description == longDescription
        })
        var externalSaved = false
        if var external = reloaded.locations.first(where: { $0.id == customID }) {
            external.aliases.append("external-editor")
            do { try reloaded.upsert(external); externalSaved = true } catch {}
        }
        if let custom = catalog.first(where: { $0.id == customID }) { openLocationEditor(custom) }
        let customResetDisabled = hw_ui_enabled(editorControls[EditorID.reset] ?? 0) == 0
        editorSet(EditorID.x, "45")
        let changedCategory = T("Другая категория", "Another category")
        editorSet(EditorID.category, changedCategory)
        let conflictKeptForm = !saveLocationEditor() && editorWindow != 0 && editorText(EditorID.x) == "45"
        reloadEditorCatalog()
        let reloadKeptForm = editorText(EditorID.x) == "45" && editorText(EditorID.category) == changedCategory
        let edited = editorWindow != 0 && saveLocationEditor()
        let afterEdit = TeleportCatalogStore(bundledLocations: bundled, userFileURL: store.userFileURL)
        let editSurvives = afterEdit.locations.contains(where: {
            $0.id == customID && $0.x == 45 && $0.category == changedCategory
                && $0.aliases.contains("external-editor") && $0.description == longDescription
        })
        selectedLocationID = customID
        configureFilters()
        deleteSelectedLocation(ask: false)
        let afterDelete = TeleportCatalogStore(bundledLocations: bundled, userFileURL: store.userFileURL)
        let deleted = !catalog.contains(where: { $0.id == customID })
            && !afterDelete.locations.contains(where: { $0.id == customID })
        let passed = dialogOpened && invalidKeptOpen && added && survivesRestart && externalSaved
            && customResetDisabled && conflictKeptForm && reloadKeptForm && edited && editSurvives && deleted
        if !passed { smokeExitStatus = 2 }
        ("UI regression persistent destination editor [" + AppLanguage.current.rawValue
            + "]: " + (passed ? "passed" : "FAILED")).withCString { hw_ui_smoke_note($0) }
        // Keep the fixture wholly disconnected for normal smoke shutdown.
        state.generation = 0
        accept(state)
    }

    private func exerciseTransitionUIState() {
        var state = EngineSnapshot()
        state.attached = true; state.pid = 54046; state.build = 70888
        state.active = true; state.flyActive = true
        state.speedPendingRestore = true; state.flyPendingRestore = true; state.pendingRestore = true
        state.generation = 40
        accept(state)
        let cleanupAvailable = hw_ui_enabled(control(ID.speed)) != 0
            && hw_ui_enabled(control(ID.fly)) != 0 && hw_ui_enabled(control(ID.refresh)) != 0
            && hw_ui_checked(control(ID.speed)) != 0 && hw_ui_checked(control(ID.fly)) != 0
            && hw_ui_enabled(control(ID.slider)) == 0 && hw_ui_enabled(control(ID.teleport)) == 0
        state.ready = true; state.speedReady = true; state.flyReady = true
        state.active = false; state.flyActive = false
        state.speedPendingRestore = false; state.flyPendingRestore = false; state.pendingRestore = false
        state.currentMapID = 0; state.generation = 41
        accept(state)
        let recoveredOff = hw_ui_enabled(control(ID.speed)) != 0 && hw_ui_enabled(control(ID.fly)) != 0
            && hw_ui_checked(control(ID.speed)) == 0 && hw_ui_checked(control(ID.fly)) == 0
            && hw_ui_enabled(control(ID.refresh)) != 0 && lastPosition == nil
        let passed = cleanupAvailable && recoveredOff
        if !passed { smokeExitStatus = 2 }
        ("UI regression transition recovery controls [" + AppLanguage.current.rawValue
            + "]: " + (passed ? "passed" : "FAILED")).withCString { hw_ui_smoke_note($0) }
        accept(EngineSnapshot())
    }

    private func accept(_ value: EngineSnapshot) {
        let connectionChanged = value.pid != snapshot.pid || value.build != snapshot.build
            || value.attached != snapshot.attached
        let mapChanged = (value.attached || snapshot.attached)
            && value.currentMapID != snapshot.currentMapID
        let positionChanged = lastPosition != nil && value.generation != lastPosition!.generation
        snapshot = value
        if connectionChanged || mapChanged || positionChanged || !value.attached && lastPosition != nil {
            lastPosition = nil
            saved = [nil, nil, nil]
            for id in [ID.x, ID.y, ID.z] { set(id, "") }
        }
        if connectionChanged || mapChanged {
            selectedLocationID = nil
            mapSelection = nil
            configureFilters()
        }
        render()
    }

    private func perform(_ action: @escaping (OpaquePointer) -> HWPosition?,
                         completion: ((HWPosition?) -> Void)? = nil) {
        guard !busy, !tickPending, !closing, let engine else { return }
        // Reset before exposing the queued operation to Cancel/Close. Resetting
        // inside the worker would erase a cancellation issued while it waits.
        hw_engine_reset_cancel(engine)
        busy = true
        notice = nil
        render()
        worker.async { [weak self] in
            guard let self else { return }
            let result = action(engine)
            let state = EngineSnapshot(engine)
            self.postUI { [weak self] in
                guard let self else { return }
                self.busy = false
                self.accept(state)
                if state.active {
                    self.multiplier = state.multiplier
                    self.set(ID.custom, number(state.multiplier))
                    hw_ui_slider_position(self.control(ID.slider), Int32((state.multiplier * 100).rounded()))
                }
                completion?(result)
                self.render()
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func tick() {
        guard !busy, !tickPending, !closing, !closed, let engine else { return }
        tickPending = true
        worker.async { [weak self] in
            guard let self else { return }
            _ = hw_engine_tick(engine)
            let state = EngineSnapshot(engine)
            self.postUI { [weak self] in
                guard let self else { return }
                self.tickPending = false
                self.accept(state)
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func refreshProcesses() {
        guard !busy, !closing, !snapshot.attached else { return }
        busy = true
        render()
        worker.async { [weak self] in
            guard let self else { return }
            var result = [HWProcess](repeating: HWProcess(), count: 128)
            let count = result.withUnsafeMutableBufferPointer {
                hw_list_processes($0.baseAddress, Int32($0.count))
            }
            result = Array(result.prefix(max(0, min(Int(count), result.count))))
            self.postUI { [weak self] in
                guard let self else { return }
                self.processes = result
                if let pid = self.selectedPID, !result.contains(where: { $0.pid == pid }) {
                    self.selectedPID = nil
                }
                self.busy = false
                self.repopulateProcesses()
                self.render()
                if self.closing { self.beginShutdown() }
            }
        }
    }

    private func repopulateProcesses() {
        let placeholder = processes.isEmpty
            ? T("WoW не запущен", "WoW is not running")
            : L("Выбери запущенный WoW.")
        let values = [placeholder] + processes.map {
            cName($0) + " · " + String($0.pid)
                + ($0.supported != 0 ? "" : T(" · неподдерживаемый", " · unsupported"))
        }
        let index = selectedPID.flatMap { pid in processes.firstIndex(where: { $0.pid == pid }) }.map { $0 + 1 } ?? 0
        combo(ID.client, values, selected: index)
    }

    private var positionIsCurrent: Bool {
        guard let position = lastPosition else { return false }
        return snapshot.attached && snapshot.ready && snapshot.generation == position.generation
            && snapshot.currentMapID == position.mapID
    }

    private var teleportAllowed: Bool {
        positionIsCurrent && snapshot.teleportReady && !snapshot.pendingRestore
    }

    private func render() {
        guard window != 0, !controls.isEmpty else { return }
        let idle = !busy && !tickPending && !closing
        let writing = idle && snapshot.ready && snapshot.attached && !snapshot.pendingRestore
        let speedWriting = writing && snapshot.speedReady
        let selectedProcess = selectedPID.flatMap { pid in processes.first(where: { $0.pid == pid }) }
        set(ID.connect, snapshot.attached ? T("Отключить", "Disconnect") : L("Подключить"))
        set(ID.refresh, snapshot.attached ? T("Найти", "Find player") : T("Обновить", "Refresh"))
        set(ID.badge, snapshot.attached
            ? (snapshot.active ? T("СКОРОСТЬ ВКЛЮЧЕНА", "SPEED ENABLED") : T("ПОДКЛЮЧЕНО", "CONNECTED"))
                + " · " + String(snapshot.build)
            : T("WINDOWS x64 · НЕ ПОДКЛЮЧЕНО", "WINDOWS x64 · DISCONNECTED"))
        enable(ID.language, idle && !snapshot.attached)
        enable(ID.client, idle && !snapshot.attached && !processes.isEmpty)
        enable(ID.refresh, idle && (!snapshot.attached || !snapshot.ready
            || !snapshot.active && !snapshot.flyActive && !snapshot.pendingRestore))
        enable(ID.connect, idle && (snapshot.attached || (selectedProcess.map { $0.supported != 0 } ?? false)))
        enable(ID.cancel, busy && !closing)
        enable(ID.map, !closing && !snapshot.attached)
        enable(ID.speed, speedWriting || idle && (snapshot.active || snapshot.speedPendingRestore))
        hw_ui_check(control(ID.speed), snapshot.active || snapshot.speedPendingRestore ? 1 : 0)
        enable(ID.slider, speedWriting)
        enable(ID.custom, speedWriting)
        enable(ID.apply, speedWriting)
        for index in presets.indices { enable(ID.presetBase + index, speedWriting) }
        enable(ID.climb, false)
        hw_ui_check(control(ID.climb), 0)
        enable(ID.fly, writing && snapshot.flyReady
            || idle && (snapshot.flyActive || snapshot.flyPendingRestore))
        hw_ui_check(control(ID.fly), snapshot.flyActive || snapshot.flyPendingRestore ? 1 : 0)
        set(ID.multiplier, number(multiplier) + "×")
        set(ID.speeds, snapshot.ready
            ? T("Бег: ", "Run: ") + number(snapshot.run) + " · " + T("Полёт: ", "Flight: ") + number(snapshot.flight)
            : T("Подключись к персонажу, чтобы включить скорость.", "Connect to your character to enable speed."))
        enable(ID.readPosition, writing)
        if let p = lastPosition, positionIsCurrent {
            set(ID.position, "X " + number(p.x) + " · Y " + number(p.y) + " · Z " + number(p.z)
                + " · " + T("карта ", "map ") + String(p.mapID))
        } else { set(ID.position, T("Сначала считай текущую позицию.", "Read the current position first.")) }
        for id in [ID.x, ID.y, ID.z, ID.teleport] { enable(id, writing && teleportAllowed) }
        for index in saved.indices {
            let p = saved[index]
            set(ID.savedLabelBase + index, p.map {
                String(index + 1) + " · " + number($0.x, digits: 1) + ", "
                    + number($0.y, digits: 1) + ", " + number($0.z, digits: 1)
            } ?? (String(index + 1) + " · " + T("пусто", "empty")))
            enable(ID.saveBase + index, writing && positionIsCurrent)
            enable(ID.goBase + index, writing && teleportAllowed
                && p?.generation == snapshot.generation && p?.mapID == lastPosition?.mapID)
        }
        let selected = selectedLocation
        enable(ID.addLocation, !closing && catalogStore != nil)
        enable(ID.editLocation, !closing && selected != nil && catalogStore != nil)
        enable(ID.deleteLocation, !closing && selected != nil && catalogStore != nil)
        enable(ID.fill, idle && teleportAllowed && selected?.isAvailable == true
            && selected?.mapID == lastPosition?.mapID)
        let status = closing ? T("Возвращаю исходные настройки перед закрытием…", "Restoring movement settings before closing…")
            : busy ? T("Выполняется операция… ", "Working… ") + snapshot.message
            : notice ?? snapshot.message
        set(ID.status, status.isEmpty ? L("Запусти WoW и нажми обновить.") : status)
        renderLocationDescription()
        if editorWindow != 0 {
            hw_ui_enable(editorControls[EditorID.current] ?? 0,
                idle && snapshot.attached && snapshot.ready && !snapshot.pendingRestore ? 1 : 0)
        }
    }

    private var selectedLocation: TeleportLocation? {
        selectedLocationID.flatMap { id in visibleLocations.first(where: { $0.id == id }) }
    }

    private func familyLocations() -> [TeleportLocation] {
        // A valid map zero is different from an unknown map. Do not call the
        // position-read API here: map browsing must never acquire a TP token.
        guard snapshot.attached else { return catalog }
        guard let mapID = snapshot.currentMapID else { return [] }
        let family = snapshot.build == 68974 ? "midnight" : "forever"
        return catalog.filter { $0.mapID == mapID && $0.supports(clientFamily: family) }
    }

    private func configureFilters() {
        let wasUpdating = updating
        updating = true
        defer { updating = wasUpdating }
        let locations = familyLocations()
        let categories = Array(Set(locations.map(\.category))).sorted()
        categoryKeys = [nil] + categories.map { Optional($0) }
        if let selected = categorySelection, !categories.contains(selected) { categorySelection = nil }
        combo(ID.category, [T("Все категории", "All categories")] + categories.map { category in
            locations.first(where: { $0.category == category })?.displayCategory ?? category
        }, selected: categoryKeys.firstIndex(where: { $0 == categorySelection }) ?? 0)
        if snapshot.attached {
            mapSelection = snapshot.currentMapID
            if let mapID = snapshot.currentMapID {
                mapKeys = [mapID]
                combo(ID.map, [(locations.first?.displayMap ?? T("Текущая карта", "Current map"))
                    + " · " + String(mapID)], selected: 0)
            } else {
                mapKeys = []
                combo(ID.map, [T("Карта пока неизвестна", "Current map is not known yet")], selected: 0)
            }
        } else {
            let maps = Array(Set(locations.map(\.mapID))).sorted()
            mapKeys = [nil] + maps.map { Optional($0) }
            if let selected = mapSelection, !maps.contains(selected) { mapSelection = nil }
            combo(ID.map, [T("Все карты", "All maps")] + maps.map { id in
                (locations.first(where: { $0.mapID == id })?.displayMap ?? String(id)) + " · " + String(id)
            }, selected: mapKeys.firstIndex(where: { $0 == mapSelection }) ?? 0)
        }
        filterLocations()
    }

    private func filterLocations() {
        let query = catalogTrim(text(ID.search)).lowercased()
        visibleLocations = familyLocations().filter {
            (categorySelection == nil || $0.category == categorySelection)
                && (snapshot.attached || mapSelection == nil || $0.mapID == mapSelection)
                && (query.isEmpty || $0.matches(query))
        }
        hw_ui_list_reset(control(ID.locations))
        for location in visibleLocations {
            wide(location.displayName + " — " + location.displayMap
                 + (location.isAvailable ? "" : T(" [недоступно]", " [unavailable]"))) {
                hw_ui_list_add(control(ID.locations), $0)
            }
        }
        if !visibleLocations.contains(where: { $0.id == selectedLocationID }) {
            selectedLocationID = visibleLocations.first?.id
        }
        let selection = selectedLocationID.flatMap { id in visibleLocations.firstIndex(where: { $0.id == id }) } ?? -1
        hw_ui_list_select(control(ID.locations), Int32(selection))
        set(ID.count, String(visibleLocations.count) + " / " + String(catalog.count)
            + T(" точек · поиск RU / EN", " locations · search RU / EN"))
        render()
    }

    private func renderLocationDescription() {
        guard let location = selectedLocation else {
            set(ID.locationDescription, catalog.isEmpty
                ? T("Каталог не загружен.", "Catalog is not loaded.")
                : T("Нет подходящих мест.", "No matching destinations."))
            return
        }
        var value = location.displayName + "\n" + location.displayMap + " · "
            + T("карта ", "map ") + String(location.mapID) + "\n" + location.displayDescription
        if let reason = location.disabledReason { value += "\n" + reason }
        else if let route = location.displayRoute { value += "\n" + route }
        if let position = lastPosition, position.mapID != location.mapID {
            value += "\n" + T("Нужна другая карта: используй обычный портал или транспорт.",
                             "Different map: use a normal portal or transport first.")
        }
        set(ID.locationDescription, value)
    }

    private func editorSet(_ id: Int, _ value: String) {
        wide(value) { hw_ui_text(editorControls[id] ?? 0, $0) }
    }

    private func editorText(_ id: Int) -> String {
        let length = max(0, Int(hw_ui_text_length(editorControls[id] ?? 0)))
        var buffer = [UInt16](repeating: 0, count: length + 1)
        let count = hw_ui_get_text(editorControls[id] ?? 0, &buffer, Int32(buffer.count))
        return String(decoding: buffer.prefix(max(0, Int(count))), as: UTF16.self)
    }

    private func openLocationEditor(_ location: TeleportLocation? = nil) {
        guard !closing, catalogStore != nil else { return }
        if editorWindow != 0 { hw_ui_activate(editorWindow); return }
        editorSession &+= 1
        editorIsNew = location == nil
        var draft = location ?? TeleportCatalog.fallback
        if editorIsNew {
            draft.id = TeleportLocation.makeCustomID()
            draft.name = T("Новая точка", "New location")
            draft.nameEn = draft.name
            draft.category = T("Мои точки", "My locations")
            draft.categoryEn = draft.category
            draft.aliases = []
            draft.sourceURL = nil; draft.route = nil; draft.routeEn = nil
            draft.description = ""; draft.descriptionEn = ""
            draft.unavailableReason = nil; draft.unavailableReasonEn = nil
            draft.clientFamilies = snapshot.attached
                ? [snapshot.build == 68974 ? "midnight" : "forever"] : ["forever", "midnight"]
            draft.mapID = snapshot.currentMapID ?? mapSelection ?? 0
            let map = catalog.first(where: { $0.mapID == draft.mapID })
            draft.mapName = map?.mapName ?? T("Моя карта", "My map")
            draft.mapNameEn = map?.mapNameEn ?? draft.mapName
            if let position = lastPosition, positionIsCurrent {
                draft.x = Double(position.x); draft.y = Double(position.y); draft.z = Double(position.z)
            } else { draft.x = 0; draft.y = 0; draft.z = 0 }
        }
        editorDraft = draft
        let title = editorIsNew ? T("Добавить точку телепорта", "Add teleport destination")
            : T("Изменить точку телепорта", "Edit teleport destination")
        editorWindow = wide(title) { hw_ui_make_editor(window, $0, 600, 514) }
        guard editorWindow != 0 else {
            editorDraft = nil
            notice = T("Не удалось открыть редактор точек.", "Could not open the destination editor.")
            render(); return
        }
        let font = fonts.first ?? 0
        func create(_ id: Int, _ value: String, kind: Int32 = 0,
                    x: Int, y: Int, w: Int, h: Int) {
            let handle = wide(value) { hw_ui_control(editorWindow, Int32(id), kind, $0) }
            editorControls[id] = handle
            if kind == 3 || kind == 8 { hw_ui_limit_text(handle, kind == 8 ? 65_536 : 1_024) }
            hw_ui_set_font(handle, font)
            hw_ui_move(handle, Int32(x), Int32(y), Int32(w), Int32(h))
        }
        let rows: [(Int, String, String)] = [
            (EditorID.name, T("Название", "Name"), draft.displayName),
            (EditorID.category, T("Категория", "Category"), draft.displayCategory),
            (EditorID.mapID, T("ID карты", "Map ID"), String(draft.mapID)),
            (EditorID.mapName, T("Название карты", "Map name"), draft.displayMap)
        ]
        for (index, row) in rows.enumerated() {
            let y = 20 + index * 38
            create(300 + index, row.1, x: 20, y: y + 4, w: 148, h: 25)
            create(row.0, row.2, kind: 3, x: 172, y: y, w: 408, h: 28)
        }
        for (index, pair) in [(EditorID.x, draft.x), (EditorID.y, draft.y), (EditorID.z, draft.z)].enumerated() {
            let x = 20 + index * 190
            create(310 + index, ["X", "Y", "Z"][index], x: x, y: 178, w: 20, h: 24)
            create(pair.0, localizedCoordinate(pair.1), kind: 3, x: x + 24, y: 174, w: 156, h: 28)
        }
        create(320, T("Клиент", "Client"), x: 20, y: 218, w: 148, h: 24)
        create(EditorID.family, "", kind: 4, x: 172, y: 214, w: 244, h: 160)
        for value in [T("Forever и Midnight", "Forever and Midnight"), "Forever", "Midnight"] {
            wide(value) { hw_ui_combo_add(editorControls[EditorID.family] ?? 0, $0) }
        }
        let families = draft.clientFamilies ?? ["forever"]
        let familyIndex: Int32 = families == ["forever"] ? 1 : families == ["midnight"] ? 2 : 0
        hw_ui_combo_select(editorControls[EditorID.family] ?? 0, familyIndex)
        create(EditorID.current, T("Текущая позиция", "Current position"), kind: 1,
               x: 424, y: 214, w: 156, h: 28)
        create(321, T("Описание", "Description"), x: 20, y: 256, w: 148, h: 24)
        create(EditorID.description, draft.displayDescription, kind: 8,
               x: 172, y: 252, w: 408, h: 72)
        create(322, T("Точка сохраняется после закрытия и обновления приложения. Названия редактируются для текущего языка.",
                      "Destinations survive app restarts and updates. Names are edited for the current language."),
               x: 20, y: 338, w: 560, h: 44)
        create(EditorID.error, "", x: 20, y: 388, w: 560, h: 48)
        create(EditorID.reset, T("Сбросить изменения", "Reset changes"), kind: 1,
               x: 20, y: 458, w: 180, h: 32)
        create(EditorID.reload, T("Перечитать", "Reload catalog"), kind: 1,
               x: 208, y: 458, w: 112, h: 32)
        create(EditorID.cancel, T("Отмена", "Cancel"), kind: 1,
               x: 328, y: 458, w: 120, h: 32)
        create(EditorID.save, T("Сохранить", "Save"), kind: 1,
               x: 460, y: 458, w: 120, h: 32)
        hw_ui_enable(editorControls[EditorID.reset] ?? 0,
                     !editorIsNew && catalogStore?.isCustom(id: draft.id) == false
                        && catalogStore?.isModified(id: draft.id) == true ? 1 : 0)
        hw_ui_enable(window, 0)
        render()
        hw_ui_show(editorWindow)
        hw_ui_focus(editorControls[EditorID.name] ?? 0)
    }

    private func closeLocationEditor() {
        guard editorWindow != 0 else { return }
        let closingEditor = editorWindow
        editorSession &+= 1
        editorWindow = 0
        editorControls.removeAll()
        editorDraft = nil
        hw_ui_enable(window, 1)
        hw_ui_destroy(closingEditor)
        hw_ui_activate(window)
        render()
    }

    @discardableResult
    private func saveLocationEditor() -> Bool {
        guard var draft = editorDraft, let store = catalogStore else { return false }
        let mapText = catalogTrim(editorText(EditorID.mapID))
        let coordinates = [EditorID.x, EditorID.y, EditorID.z].map {
            Double(catalogTrim(editorText($0))
                .replacingOccurrences(of: ",", with: "."))
        }
        guard let mapID = UInt32(mapText), mapID <= 100_000,
              coordinates.allSatisfy({ $0?.isFinite == true }) else {
            editorSet(EditorID.error, T("Введи ID карты и числовые X, Y, Z.",
                                        "Enter a map ID and numeric X, Y, Z coordinates."))
            return false
        }
        let name = catalogTrim(editorText(EditorID.name)), category = catalogTrim(editorText(EditorID.category))
        let mapName = catalogTrim(editorText(EditorID.mapName)), description = editorText(EditorID.description)
        guard !name.isEmpty, !category.isEmpty, !mapName.isEmpty else {
            editorSet(EditorID.error, T("Укажи название точки, категорию и название карты.",
                                        "Enter a destination name, category and map name."))
            return false
        }
        if AppLanguage.current.usesEnglish {
            draft.nameEn = name
            draft.mapNameEn = mapName; draft.descriptionEn = description
        } else {
            draft.name = name
            draft.mapName = mapName; draft.description = description
        }
        if editorIsNew {
            draft.name = name; draft.nameEn = name
            draft.mapName = mapName; draft.mapNameEn = mapName
            draft.description = description; draft.descriptionEn = description
        }
        if editorIsNew || category != draft.displayCategory {
            if let existing = catalog.first(where: { $0.displayCategory == category }) {
                draft.category = existing.category; draft.categoryEn = existing.categoryEn
            } else {
                draft.category = category; draft.categoryEn = category
            }
        }
        draft.mapID = mapID
        draft.x = coordinates[0]!; draft.y = coordinates[1]!; draft.z = coordinates[2]!
        switch hw_ui_combo_index(editorControls[EditorID.family] ?? 0) {
        case 1: draft.clientFamilies = ["forever"]
        case 2: draft.clientFamilies = ["midnight"]
        default: draft.clientFamilies = ["forever", "midnight"]
        }
        do {
            try store.upsert(draft)
            catalog = store.locations
            categorySelection = nil
            if !snapshot.attached { mapSelection = nil }
            selectedLocationID = draft.id
            set(ID.search, "")
            closeLocationEditor()
            configureFilters()
            notice = T("Точка сохранена в личном каталоге.", "Destination saved to your personal catalog.")
            render()
            return true
        } catch {
            editorSet(EditorID.error, T("Не удалось сохранить точку: ", "Could not save destination: ")
                + error.localizedDescription)
            return false
        }
    }

    private func editorReadCurrentPosition() {
        guard editorWindow != 0, snapshot.ready, snapshot.attached, !snapshot.pendingRestore else { return }
        let session = editorSession, draftID = editorDraft?.id
        perform({ engine in
            var position = HWPosition()
            return hw_engine_read_position(engine, &position) != 0 ? position : nil
        }, completion: { [weak self] position in
            guard let self, self.editorWindow != 0, self.editorSession == session,
                  self.editorDraft?.id == draftID else { return }
            guard let position, self.snapshot.ready, self.snapshot.attached,
                  position.generation == self.snapshot.generation,
                  self.snapshot.currentMapID == position.mapID else {
                self.editorSet(EditorID.error, self.snapshot.message)
                return
            }
            self.lastPosition = position
            self.editorSet(EditorID.mapID, String(position.mapID))
            if let map = self.catalog.first(where: { $0.mapID == position.mapID }) {
                self.editorSet(EditorID.mapName, map.displayMap)
            }
            for pair in [(EditorID.x, position.x), (EditorID.y, position.y), (EditorID.z, position.z)] {
                self.editorSet(pair.0, localizedCoordinate(Double(pair.1)))
            }
            self.editorSet(EditorID.error, "")
        })
    }

    private func confirm(_ title: String, _ message: String, owner: UInt? = nil) -> Bool {
        wide(title) { titlePointer in
            wide(message) { hw_ui_confirm(owner ?? window, titlePointer, $0) != 0 }
        }
    }

    private func deleteSelectedLocation(ask: Bool = true) {
        guard let location = selectedLocation, let store = catalogStore else { return }
        guard !ask || confirm(T("Удалить точку", "Delete destination"),
                              location.displayName + "\n" + T("Удалить из личного каталога?", "Remove from your catalog?")) else { return }
        do {
            try store.remove(id: location.id)
            catalog = store.locations
            selectedLocationID = nil
            configureFilters()
            notice = T("Точка удалена из каталога.", "Destination removed from the catalog.")
        } catch {
            notice = T("Не удалось удалить точку: ", "Could not delete destination: ") + error.localizedDescription
        }
        render()
    }

    private func resetEditedLocation() {
        guard let draft = editorDraft, let store = catalogStore,
              !store.isCustom(id: draft.id),
              confirm(T("Сбросить изменения", "Reset changes"),
                      T("Вернуть исходную точку из встроенного каталога?", "Restore the original bundled destination?"),
                      owner: editorWindow) else { return }
        do {
            try store.reset(id: draft.id)
            catalog = store.locations
            closeLocationEditor()
            configureFilters()
        } catch {
            editorSet(EditorID.error, error.localizedDescription)
        }
    }

    private func reloadEditorCatalog() {
        guard let store = catalogStore else { return }
        do {
            try store.reload()
            catalog = store.locations
            if let id = editorDraft?.id, let latest = catalog.first(where: { $0.id == id }) {
                editorDraft = latest
            }
            configureFilters()
            editorSet(EditorID.error,
                T("Каталог перечитан, введённые поля сохранены. Проверь их перед сохранением.",
                  "Catalog reloaded; your form values were kept. Review them before saving."))
        } catch {
            editorSet(EditorID.error, error.localizedDescription)
        }
    }

    private func handleEditor(_ nativeWindow: UInt, _ message: UInt32, _ wp: UInt, _ lp: Int) -> Int {
        switch message {
        case 0x0010: closeLocationEditor(); return 0
        case 0x0002: return 0 // An editor closing must never quit the application loop.
        case 0x0133, 0x0134, 0x0135, 0x0138: return hw_ui_control_colour(wp, lp, 0)
        case 0x0111:
            guard nativeWindow == editorWindow, Int((wp >> 16) & 0xffff) == 0 else { return 0 }
            switch Int(wp & 0xffff) {
            case EditorID.save: _ = saveLocationEditor()
            case EditorID.cancel: closeLocationEditor()
            case EditorID.current: editorReadCurrentPosition()
            case EditorID.reset: resetEditedLocation()
            case EditorID.reload: reloadEditorCatalog()
            default: break
            }
            return 0
        default: return hw_ui_default(nativeWindow, message, wp, lp)
        }
    }

    private func connectOrDisconnect() {
        if snapshot.attached {
            perform({ engine in _ = hw_engine_detach(engine); return nil })
        } else if let pid = selectedPID {
            perform({ engine in
                if hw_engine_attach(engine, pid) != 0 {
                    _ = hw_engine_discover(engine, nil, nil)
                }
                return nil
            }, completion: { [weak self] _ in self?.configureFilters() })
        }
    }

    private func setMultiplier(_ value: Float, applyActive: Bool = true) {
        guard snapshot.speedReady else { render(); return }
        guard value.isFinite, value >= 1, value <= 10 else {
            notice = T("Множитель должен быть числом от 1 до 10.", "The multiplier must be a number from 1 to 10.")
            render(); return
        }
        multiplier = value
        set(ID.custom, number(value))
        hw_ui_slider_position(control(ID.slider), Int32((value * 100).rounded()))
        render()
        if applyActive && snapshot.active {
            perform({ engine in _ = hw_engine_set_speed(engine, value); return nil })
        }
    }

    private func customMultiplier() {
        guard let value = Float(text(ID.custom).replacingOccurrences(of: ",", with: ".")) else {
            notice = T("Введи числовой множитель от 1 до 10.", "Enter a numeric multiplier from 1 to 10.")
            render(); return
        }
        setMultiplier(value)
    }

    private func readPosition(save index: Int? = nil) {
        perform({ engine in
            var position = HWPosition()
            return hw_engine_read_position(engine, &position) != 0 ? position : nil
        }, completion: { [weak self] position in
            guard let self, let position, self.snapshot.attached, self.snapshot.ready,
                  position.generation == self.snapshot.generation else { return }
            self.lastPosition = position
            if let index { self.saved[index] = position }
            self.render()
        })
    }

    private func teleport(to position: HWPosition) {
        guard teleportAllowed, position.generation == snapshot.generation,
              position.mapID == lastPosition?.mapID else { return }
        let savedBefore = saved
        let expectedPID = snapshot.pid, expectedBuild = snapshot.build
        perform({ engine in
            var target = position
            // Exactly one write attempt. Only a confirmed explicit teleport
            // permits this subsequent read to acquire a fresh operation token.
            guard hw_engine_teleport(engine, &target) != 0 else { return nil }
            var refreshed = HWPosition()
            guard hw_engine_read_position(engine, &refreshed) != 0 else { return nil }
            return refreshed
        }, completion: { [weak self] refreshed in
            _ = self?.completeTeleportRefresh(refreshed, target: position, savedBefore: savedBefore,
                                             expectedPID: expectedPID, expectedBuild: expectedBuild)
        })
    }

    /// Called only by the explicit successful-TP/read chain (or synthetic UI
    /// tests). An arbitrary read or generation change never rebinds saved slots.
    @discardableResult
    private func completeTeleportRefresh(_ refreshed: HWPosition?, target: HWPosition,
                                         savedBefore: [HWPosition?], expectedPID: Int32,
                                         expectedBuild: Int32) -> Bool {
        let expectedGeneration: UInt64 = target.generation == UInt64.max ? 1 : target.generation + 1
        guard let refreshed, target.generation != 0,
              refreshed.generation == expectedGeneration,
              refreshed.mapID == target.mapID,
              !closing, snapshot.attached, snapshot.ready, snapshot.teleportReady,
              snapshot.pid == expectedPID, snapshot.build == expectedBuild,
              snapshot.currentMapID == target.mapID,
              snapshot.generation == refreshed.generation, !snapshot.pendingRestore else {
            lastPosition = nil
            saved = [nil, nil, nil]
            for id in [ID.x, ID.y, ID.z] { set(id, "") }
            notice = snapshot.message + "\n" + T("Считай позицию заново перед следующим телепортом.",
                                                "Read the position again before the next teleport.")
            render()
            return false
        }
        lastPosition = refreshed
        saved = savedBefore.map { old in
            guard var position = old, position.mapID == target.mapID,
                  position.generation == target.generation else { return nil }
            position.generation = refreshed.generation
            return position
        }
        set(ID.x, localizedCoordinate(Double(refreshed.x)))
        set(ID.y, localizedCoordinate(Double(refreshed.y)))
        set(ID.z, localizedCoordinate(Double(refreshed.z)))
        notice = T("Координаты обновлены. Сохранённые точки доступны; сделай шаг в игре.",
                   "Position refreshed. Saved locations remain available; take a step in game.")
        render()
        return true
    }

    private func teleportCoordinates() {
        guard var target = lastPosition, teleportAllowed else { return }
        let values = [ID.x, ID.y, ID.z].map {
            Float(text($0).trimmingCharacters(in: .whitespacesAndNewlines).replacingOccurrences(of: ",", with: "."))
        }
        guard values.allSatisfy({ $0?.isFinite == true }) else {
            notice = T("Введи корректные числовые X, Y и Z.", "Enter valid numeric X, Y and Z coordinates.")
            render(); return
        }
        target.x = values[0]!; target.y = values[1]!; target.z = values[2]!
        teleport(to: target)
    }

    private func changeLanguage() {
        guard !snapshot.attached, !busy, !tickPending, !closing else { return }
        let language: AppLanguage = hw_ui_combo_index(control(ID.language)) == 1 ? .ru : .en
        AppLanguage.select(language)
        notice = nil
        localize()
        set(ID.custom, number(multiplier))
        if let engine {
            worker.async { [weak self] in
                hw_engine_set_language(engine, language.usesEnglish ? 1 : 0)
                let state = EngineSnapshot(engine)
                self?.postUI { [weak self] in self?.accept(state) }
            }
        }
    }

    private func requestClose() {
        guard !closing, !closed else { return }
        closeLocationEditor()
        closing = true
        if let engine { hw_engine_cancel(engine) } // The API explicitly permits cancellation from the UI thread.
        render()
        beginShutdown()
    }

    private func beginShutdown() {
        guard closing, !busy, !tickPending, !closed else { return }
        guard let engine else {
            closed = true
            hw_ui_destroy(window)
            return
        }
        busy = true
        worker.async { [weak self] in
            guard let self else { return }
            _ = hw_engine_detach(engine)
            let state = EngineSnapshot(engine)
            let finished = !state.attached && !state.pendingRestore
            if finished { hw_engine_destroy(engine) }
            self.postUI { [weak self] in
                guard let self else { return }
                self.busy = false
                if finished {
                    self.engine = nil
                    self.closed = true
                    hw_ui_stop_timer(self.window)
                    hw_ui_destroy(self.window)
                } else {
                    self.closing = false
                    self.accept(state)
                    self.notice = T("Восстановление ещё не завершено. Приземлись в игре и повтори отключение или закрытие.",
                                    "Restoration is still pending. Land in game, then retry disconnecting or closing.")
                    self.render()
                }
            }
        }
    }

    func handle(_ nativeWindow: UInt, _ message: UInt32, _ wp: UInt, _ lp: Int) -> Int {
        if nativeWindow != window { return handleEditor(nativeWindow, message, wp, lp) }
        switch message {
        case uiCompletionMessage: deliverCompletions(); return 0
        case 0x0005: layout(); return 0 // WM_SIZE
        case 0x0024: hw_ui_minimum_size(nativeWindow, lp, 1080, 875); return 0 // WM_GETMINMAXINFO
        case 0x0113:
            smokeTicks += 1
            if smokeUIStates {
                if smokeTicks == 2 { exerciseSmokeUIState(unicode: false) }
                if smokeTicks == 4 { exerciseSmokeUIState(unicode: true) }
                if smokeTicks == 6 { exerciseSmokeUIState(unicode: true, readOnlyReady: true) }
                if smokeTicks == 8 { exerciseExperimentalUIState() }
                if smokeTicks == 10 { exerciseMapScopeUIState() }
                if smokeTicks == 12 { exerciseTeleportSlotUIState() }
                if smokeTicks == 14 { exerciseCatalogEditorUIState() }
                if smokeTicks == 16 { exerciseTransitionUIState() }
                if smokeTicks >= 18 && !busy && !tickPending { requestClose() }
                return 0
            }
            if smokeTest && smokeTicks >= 8 && !busy && !tickPending { requestClose() }
            else { tick() }
            return 0 // WM_TIMER
        case 0x0010: requestClose(); return 0 // WM_CLOSE
        case 0x0002:
            closed = true
            hw_ui_stop_timer(window)
            hw_ui_quit()
            return 0
        case 0x0133, 0x0134, 0x0135, 0x0138:
            let id = Int(hw_ui_control_id(lp))
            let accent = [ID.title, ID.multiplier, ID.badge].contains(id)
            return hw_ui_control_colour(wp, lp, accent ? 1 : 0)
        case 0x0114: // WM_HSCROLL: only apply after the drag is released.
            if UInt(bitPattern: lp) == control(ID.slider) {
                let value = Float(hw_ui_slider_value(control(ID.slider))) / 100
                let code = Int(wp & 0xffff)
                setMultiplier(value, applyActive: code != 5)
            }
            return 0
        case 0x0111:
            guard !updating, !closing else { return 0 }
            let id = Int(wp & 0xffff), notification = Int((wp >> 16) & 0xffff)
            if id == ID.search && notification == 0x0300 { filterLocations(); return 0 }
            if notification == 1 {
                switch id {
                case ID.language: changeLanguage()
                case ID.client:
                    let index = Int(hw_ui_combo_index(control(ID.client))) - 1
                    selectedPID = processes.indices.contains(index) ? processes[index].pid : nil
                    render()
                case ID.category:
                    let index = Int(hw_ui_combo_index(control(ID.category)))
                    categorySelection = categoryKeys.indices.contains(index) ? categoryKeys[index] : nil
                    filterLocations()
                case ID.map:
                    let index = Int(hw_ui_combo_index(control(ID.map)))
                    mapSelection = mapKeys.indices.contains(index) ? mapKeys[index] : nil
                    filterLocations()
                case ID.locations:
                    let index = Int(hw_ui_list_index(control(ID.locations)))
                    selectedLocationID = visibleLocations.indices.contains(index) ? visibleLocations[index].id : nil
                    render()
                default: break
                }
                return 0
            }
            guard notification == 0 else { return 0 }
            if id == ID.cancel {
                if let engine { hw_engine_cancel(engine) }
                notice = T("Отменяю операцию…", "Cancelling the operation…")
                render(); return 0
            }
            switch id {
            case ID.addLocation: openLocationEditor(); return 0
            case ID.editLocation:
                if let location = selectedLocation { openLocationEditor(location) }
                return 0
            case ID.deleteLocation: deleteSelectedLocation(); return 0
            default: break
            }
            guard !busy, !tickPending else { return 0 }
            switch id {
            case ID.refresh:
                if snapshot.attached {
                    perform({ engine in _ = hw_engine_discover(engine, nil, nil); return nil })
                } else { refreshProcesses() }
            case ID.connect: connectOrDisconnect()
            case ID.speed:
                let enable = hw_ui_checked(control(ID.speed)) != 0
                guard !enable || snapshot.ready && snapshot.speedReady && !snapshot.pendingRestore else {
                    render(); return 0
                }
                let value = multiplier
                perform({ engine in
                    if enable { _ = hw_engine_set_speed(engine, value) }
                    else { _ = hw_engine_disable(engine) }
                    return nil
                })
            case ID.fly:
                let enable = hw_ui_checked(control(ID.fly))
                guard enable == 0 || snapshot.ready && snapshot.flyReady && !snapshot.pendingRestore else {
                    render(); return 0
                }
                perform({ engine in _ = hw_engine_set_fly(engine, enable); return nil })
            case ID.apply: customMultiplier()
            case ID.readPosition: readPosition()
            case ID.teleport: teleportCoordinates()
            case ID.fill:
                if let location = selectedLocation, location.isAvailable,
                   teleportAllowed, location.mapID == lastPosition?.mapID {
                    set(ID.x, localizedCoordinate(location.x))
                    set(ID.y, localizedCoordinate(location.y))
                    set(ID.z, localizedCoordinate(location.z))
                }
            default:
                if presets.indices.contains(id - ID.presetBase) {
                    setMultiplier(presets[id - ID.presetBase])
                } else if saved.indices.contains(id - ID.saveBase) {
                    readPosition(save: id - ID.saveBase)
                } else if saved.indices.contains(id - ID.goBase), let position = saved[id - ID.goBase] {
                    teleport(to: position)
                }
            }
            return 0
        default: return hw_ui_default(nativeWindow, message, wp, lp)
        }
    }

    func releaseFonts() {
        for font in fonts { hw_ui_delete_font(font) }
        fonts.removeAll()
        if let directory = smokeCatalogDirectory { try? FileManager.default.removeItem(at: directory) }
    }
}

@_cdecl("hwow_swift_window_proc")
public func dispatchHWoWWindowsMessage(_ window: UInt, _ message: UInt32,
                                      _ wparam: UInt, _ lparam: Int) -> Int {
    guard let application = currentWindowsApplication else {
        return hw_ui_default(window, message, wparam, lparam)
    }
    return application.handle(window, message, wparam, lparam)
}

@main
private enum HWoWWindowsMain {
    static func main() {
        if let flag = CommandLine.arguments.firstIndex(of: "--language"),
           CommandLine.arguments.indices.contains(flag + 1),
           let language = AppLanguage(rawValue: CommandLine.arguments[flag + 1]) {
            AppLanguage.select(language)
        }
        let application = WindowsApplication()
        currentWindowsApplication = application
        guard application.open() else { hw_ui_exit(1); return }
        let result = hw_ui_loop(application.window)
        application.releaseFonts()
        currentWindowsApplication = nil
        if application.smokeExitStatus != 0 { hw_ui_exit(application.smokeExitStatus) }
        if result != 0 { hw_ui_exit(result) }
    }
}

